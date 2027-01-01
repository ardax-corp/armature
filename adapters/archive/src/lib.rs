//! Optional mixed AOT backend for trusted, optimized Coil MIR.
//! Enable `leaves` without the default `cli` feature in a compiler host.
#![cfg(feature = "leaves")]

mod cleanup;
mod continuation;
mod tag_input;
mod return_tail;
pub use return_tail::{block_tails, return_tails, BlockTail, ReturnTail};
pub use continuation::{continuation_prefix, package_continuation, projected_prefix, selected_prefix};
mod leaf_batch;
mod package_group;
pub use package_group::{
    compile_checked_package_group, compile_package_group, compile_package_result_group,
    compile_unpolled_checked_package_group, package_failure_site, PackageGroup,
};
mod raw;

// The shared producer also has entry points for the archive CLI, debug
// maps and runtime imports. Keep those private to this library target.
#[allow(dead_code)]
mod bridge;
#[allow(dead_code)]
mod externs;
#[allow(dead_code)]
mod locations;
#[allow(dead_code)]
mod typed;

use compiler::native_mir::{
    MirBinOp as Bin, MirInst, MirTy, MirUnaryOp, NativeBody, ValueId,
};

/// A complete function body with no relocations, data or unwind dependencies.
#[derive(Debug)]
pub struct Leaf {
    pub bytes: Vec<u8>,
    /// Required byte alignment of the first instruction.
    pub align: u64,
    /// Conservative bound below the caller's SP immediately before calling,
    /// including the x86-64 return address. Budget outgoing arguments separately.
    pub stack_bytes: usize,
}

/// Package-only implementation. Empty sites mean a nontrapping result.
/// Multiple results use two I64 registers and, when needed, a trailing
/// pointer to caller storage. See [package_output_words] for its size.
/// Checked implementations return (value, 0) or (MIR destination, reason)
/// in two I64 words. F64 values keep their original bits, Bool is 0 or 1.
#[derive(Debug)]
pub struct PackageLeaf {
    pub code: Leaf,
    /// Original MIR destination IDs in block/instruction order.
    pub sites: Vec<ValueId>,
}

#[derive(Clone, Copy, PartialEq)]
enum Mode {
    Plain, Package, Unpolled, Functions, Results, Continuations, Selected, Projected, Group, ResultGroup,
    CheckedGroup { allow_loops: bool },
}

pub use typed::package_output_words;

// The wrapper and the generated body must agree on which integer
// operations can report a source-located arithmetic failure.
fn checked_site(f: &compiler::native_mir::MirFunc, inst: &MirInst) -> Option<ValueId> {
    let dest = match inst {
        MirInst::Bin {
            dest, ty: MirTy::I64, lhs, rhs,
            op: Bin::Add | Bin::Sub | Bin::Mul | Bin::Div | Bin::Rem | Bin::Shl | Bin::Shr | Bin::Pow,
        } if f.ty(*lhs) == MirTy::I64 && f.ty(*rhs) == MirTy::I64 => *dest,
        MirInst::Unary { dest, op: MirUnaryOp::Neg, src } if f.ty(*src) == MirTy::I64 => *dest,
        _ => return None,
    };
    (f.ty(dest) == MirTy::I64).then_some(dest)
}

fn eligible(body: &NativeBody, mode: Mode) -> Result<Vec<ValueId>, String> {
    let f = &body.mir;
    if f.debug_keep || f.keep_lines {
        return Err("requires debug or coverage instrumentation".into());
    }
    let scalar = typed::live_calls::scalar;
    let checked_group = matches!(mode, Mode::CheckedGroup { .. });
    let group = checked_group || matches!(mode, Mode::Group | Mode::ResultGroup);
    let wide = checked_group || matches!(mode, Mode::Results | Mode::ResultGroup);
    let pairs = mode == Mode::Functions || wide;
    if f.params.len() > 256 || !f.ret_ty.is_some_and(scalar)
        || f.ret_hi_ty.is_some_and(|ty| !pairs || !scalar(ty))
        || (!f.ret_more_tys.is_empty() && (!wide || !f.ret_more_tys.iter().copied().all(scalar)))
        || f.params.iter().any(|&p| !scalar(f.ty(p)))
    {
        return Err("unsupported scalar parameter or result signature".into());
    }
    f.verify()?;
    let mut sites = Vec::new();
    if mode != Mode::Plain {
        let loops = matches!(mode, Mode::Unpolled | Mode::Functions | Mode::Results
            | Mode::CheckedGroup { allow_loops: true });
        let accepted = typed::live_calls::safe_body(f, loops, pairs, |inst| {
            if group && matches!(inst, MirInst::Call { .. }) {
                // The full signature is checked against the selected callee
                // once the group's label map has been built.
                return matches!(inst, MirInst::Call { dest_hi, dest_more, .. }
                    if wide || (dest_hi.is_none() && dest_more.is_empty()));
            }
            if group && !checked_group { return false; }
            let Some(dest) = checked_site(f, inst) else { return false };
            // Checked groups encode the definition and destination in the
            // site word. Only individual leaves need a separate site list.
            if !group { sites.push(dest); }
            true
        });
        if !accepted {
            return Err(if loops { "requires scalar package leaf MIR without incoming entry edges" }
                else { "requires scalar package leaf MIR with forward branches only" }.into());
        }
        if package_output_words(f, checked_group || !sites.is_empty()) != 0 {
            typed::check_pair_buffer(f)?;
        }
        if group || (loops && f.blocks.len() > 1) {
            // Ordinary MIR verification permits later definitions for phi
            // operands. Check they are actually available on each backedge.
            f.verify_dominance()?;
            // Phi inputs in the typed producer are keyed by predecessor
            // block, so they cannot distinguish two edges from one branch.
            for block in &f.blocks {
                if let Some(compiler::native_mir::Terminator::Br { taken, not_taken, .. }) = &block.term
                    && taken == not_taken
                    && matches!(f.block(*taken).insts.first(), Some(MirInst::Phi { .. }))
                {
                    return Err("ambiguous parallel edges into phi block".into());
                }
            }
        }
    } else if !typed::live_calls::safe(f) {
        return Err("requires nontrapping scalar leaf MIR with forward branches only".into());
    }
    Ok(sites)
}

/// Compile Linux leaf candidates in request order using "x86_64",
/// "aarch64", "riscv64" or "riscv64+v". Both RV64 targets use LP64D.
/// The host must submit only ordinary platform ABI implementations,
/// excluding tail calling conventions, runtime entries, debugger stops,
/// stack checks and any body requiring extra instrumentation or unwind data.
/// The host remains responsible for entry wrappers and fallback on refusal.
///
/// I64 and F64 use their ordinary scalar ABI. Pass Bool as a normalized
/// I32 (0 or 1). For a Bool result only bit zero of the I32 is significant.
/// A host using I64 words must normalize inputs before narrowing and mask
/// results with 1 before widening. This also works with C `_Bool` callers.
///
/// The outer error denotes a target, runtime or batch failure. Each inner
/// error declines only that request. No body is installed by this call.
pub fn compile_leaves(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool,
) -> Result<Vec<Result<Leaf, String>>, String> {
    Ok(run(bodies, indices, arch, optimize, Mode::Plain)?.into_iter()
        .map(|item| item.map(|leaf| leaf.code)).collect())
}

/// As `compile_leaves`, but the host must also handle checked package
/// implementations with an I64 pair result, using `PackageLeaf::sites`.
pub fn compile_package_leaves(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool,
) -> Result<Vec<Result<PackageLeaf, String>>, String> {
    run(bodies, indices, arch, optimize, Mode::Package)
}

/// Like `compile_package_leaves`, also accepts scalar loops. The caller must
/// establish that no loop requires a cancellation, stack, GC or other runtime
/// poll. The wrapper must still perform the usual entry checks. This API
/// makes no termination guarantee and is not a live-owner safety proof.
pub fn compile_unpolled_package_leaves(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool,
) -> Result<Vec<Result<PackageLeaf, String>>, String> {
    run(bodies, indices, arch, optimize, Mode::Unpolled)
}

/// As `compile_unpolled_package_leaves`, also accepting two scalar results.
/// Nontrapping pairs return two I64 words directly. Checked pairs take an
/// extra final I64 pointing at a writable, aligned eight-byte slot. On
/// success they store the second result there and return (first, 0).
/// Failure leaves the slot untouched and returns (site, reason).
pub fn compile_package_functions(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool,
) -> Result<Vec<Result<PackageLeaf, String>>, String> {
    run(bodies, indices, arch, optimize, Mode::Functions)
}

/// Extends [compile_package_functions] to all scalar result widths accepted
/// by the Coil MIR verifier. The same loop and entry checks are required.
/// Append a writable, eight-byte aligned buffer of [package_output_words]
/// words when nonempty. Ordinary results return fields 1 and 2 in registers
/// and store fields 3 onward. Checked results return (field 1, 0) and store
/// fields 2 onward. Stores follow declaration order. On failure no output
/// word changes. Existing single and pair return conventions are unchanged.
pub fn compile_package_results(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool,
) -> Result<Vec<Result<PackageLeaf, String>>, String> {
    run(bodies, indices, arch, optimize, Mode::Results)
}

/// Compile only the code following leading direct calls. See
/// [package_continuation] for the parameter order and host obligations.
/// As in [compile_package_results], callers must check polling requirements
/// and keep the original implementation on refusal. Transformed bodies
/// are retained for at most one batch, even when selecting a whole package.
pub fn compile_package_continuations(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool,
) -> Result<Vec<Result<PackageLeaf, String>>, String> {
    run(bodies, indices, arch, optimize, Mode::Continuations)
}

/// An ordinary implementation or a continuation with a compact argument list.
#[derive(Debug)]
pub struct SelectedBody {
    pub leaf: PackageLeaf,
    /// None uses the original parameters. Some (including an empty list)
    /// requires executing [projected_prefix] for projected bodies or
    /// [selected_prefix] otherwise and passing exactly these
    /// original MIR values in order, before any trailing output pointer.
    pub inputs: Option<Vec<ValueId>>,
    /// For projected bodies only, replace this borrowed enum parameter
    /// with its zero-extended I64 tag after the host's entry checks.
    pub enum_tag: Option<ValueId>,
}

/// Compile ordinary scalar bodies and compact continuations in one worker.
/// Check the host obligations of [compile_package_results] and, for nonempty
/// [selected_prefix] slices, verify every direct call target and signature.
/// The wrapper executes every prefix operation in order with the original
/// error paths and source locations, including calls with no live results.
/// Only values used by the remaining MIR cross the private ABI. The fixed
/// [package_continuation] API supports a narrower prefix of literals and calls.
pub fn compile_selected_bodies(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool,
) -> Result<Vec<Result<SelectedBody, String>>, String> {
    let target = leaf_batch::target(arch)?;
    if indices.is_empty() { return Ok(Vec::new()); }
    on_worker(|| compile(bodies, indices, target, optimize, Mode::Selected,
        |leaf, inputs, enum_tag| SelectedBody { leaf, inputs, enum_tag }))
}

/// As [compile_selected_bodies], also accepting classifiers of one boxed
/// enum parameter. The host must implement [SelectedBody::enum_tag] with
/// its ordinary checked tag operation and preserve the original trap site.
/// For [SelectedBody::inputs] use [projected_prefix] instead of [selected_prefix].
/// Keep all field, length and element checks and loads in order in the wrapper,
/// using the original traps and storage conversions. Only scalar results
/// enter the private implementation.
pub fn compile_projected_bodies(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool,
) -> Result<Vec<Result<SelectedBody, String>>, String> {
    let target = leaf_batch::target(arch)?;
    if indices.is_empty() { return Ok(Vec::new()); }
    on_worker(|| compile(bodies, indices, target, optimize, Mode::Projected,
        |leaf, inputs, enum_tag| SelectedBody { leaf, inputs, enum_tag }))
}

fn run(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool, mode: Mode,
) -> Result<Vec<Result<PackageLeaf, String>>, String> {
    let target = leaf_batch::target(arch)?;
    if indices.is_empty() { return Ok(Vec::new()); }
    on_worker(|| compile(bodies, indices, target, optimize, mode, |leaf, _, _| leaf))
}

fn on_worker<T: Send>(job: impl FnOnce() -> Result<T, String> + Send) -> Result<T, String> {
    // libarmature attaches a Coil runtime to its calling thread. Never
    // replace an embedding runtime, even if entered from a Coil callback.
    std::thread::scope(|scope| {
        let worker = std::thread::Builder::new().spawn_scoped(scope, job).map_err(|e| e.to_string())?;
        worker.join().map_err(|_| "Armature compiler worker panicked")?
    })
}

// Keep small leaves together, but bound the transient typed stream for
// large ones. Always make progress, including for a single oversized MIR.
fn batch_len(bodies: &[NativeBody], indices: &[usize]) -> usize {
    let mut remaining = 16_384usize;
    for (i, &id) in indices.iter().take(128).enumerate() {
        let values = bodies.get(id).map_or(0, |body| body.mir.types.len());
        if values > remaining { return i.max(1); }
        remaining -= values;
    }
    indices.len().min(128)
}

fn compile<T>(
    bodies: &[NativeBody], indices: &[usize], target: leaf_batch::Target, optimize: bool, mode: Mode,
    assemble: impl Fn(PackageLeaf, Option<Vec<ValueId>>, Option<ValueId>) -> T,
) -> Result<Vec<Result<T, String>>, String> {
    let mut backend = None;
    let mut results = Vec::with_capacity(indices.len());
    // Bound the size of temporary typed groups and machine code. Use local
    // names independent of Coil paths, overloads, labels and duplicate requests.
    let mut pending = indices;
    while !pending.is_empty() {
        let (batch, rest) = pending.split_at(batch_len(bodies, pending));
        pending = rest;
        let mut slots = Vec::new();
        let mut continuations = Vec::new();
        for &id in batch {
            let candidate = bodies.get(id).ok_or_else(|| format!("unknown body index {id}"))
                .and_then(|body| {
                    if mode == Mode::Projected && let Some(input) = tag_input::candidate(body) {
                        let (projected, sites) = tag_input::prepare(body, input)?;
                        let index = continuations.len();
                        continuations.push(projected);
                        return Ok((sites, Some(index), Some(input)));
                    }
                    let selected = matches!(mode, Mode::Selected | Mode::Projected);
                    let compact = match mode {
                        Mode::Projected => !projected_prefix(&body.mir).is_empty(),
                        Mode::Selected => !selected_prefix(&body.mir).is_empty(),
                        _ => false,
                    };
                    if mode == Mode::Continuations || compact {
                        let prepare = match mode {
                            Mode::Projected => continuation::prepare_projected,
                            Mode::Selected => continuation::prepare_compact,
                            _ => continuation::prepare,
                        };
                        let (suffix, sites) = prepare(body)?;
                        let index = continuations.len();
                        continuations.push(suffix);
                        Ok((sites, Some(index), None))
                    } else {
                        let profile = if selected { Mode::Results } else { mode };
                        Ok((eligible(body, profile)?, None, None))
                    }
                });
            match candidate {
                Err(reason) => results.push(Err(reason)),
                Ok((sites, suffix, tag)) => {
                    slots.push((results.len(), id, sites, suffix, tag));
                    results.push(Err(String::new()));
                }
            }
        }
        // Borrow the transformed bodies only after their storage stops growing.
        // Interleave ordinary bodies without copying them or reordering sites.
        let selected: Vec<_> = slots.iter().map(|&(_, id, _, suffix, _)| {
            suffix.map_or(&bodies[id], |i| &continuations[i])
        }).collect();
        if selected.is_empty() { continue; }
        let host = match &mut backend {
            Some(host) => host,
            None => backend.insert(bridge::Backend::new()?),
        };
        let status = if mode != Mode::Plain {
            slots.iter().map(|(_, _, sites, _, _)| !sites.is_empty()).collect()
        } else {
            Vec::new()
        };
        let (bytes, entries) = host.compile_verified_leaves(&selected, status, target.arch, optimize)?;
        let leaves = leaf_batch::extract(bytes, target, &entries)?;
        for ((slot, _, sites, suffix, tag), code) in slots.into_iter().zip(leaves) {
            let inputs = suffix.filter(|_| tag.is_none()).map(|i| std::mem::take(&mut continuations[i].mir.params));
            results[slot] = Ok(assemble(PackageLeaf { code, sites }, inputs, tag));
        }
    }
    Ok(results)
}

#[cfg(test)]
mod tests {
    use super::*;
    use super::typed::two_slot;
    use compiler::native_mir::{BlockId, MirBlock, MirConst, MirFunc, Terminator};

    fn binary(ty: MirTy, op: Bin) -> NativeBody {
        let mut f = MirFunc::new("sample");
        f.types = vec![ty; 3];
        f.params = vec![ValueId(0), ValueId(1)];
        f.ret_ty = Some(ty);
        f.blocks[0].insts.push(MirInst::Bin {
            dest: ValueId(2), ty, op, lhs: ValueId(0), rhs: ValueId(1),
        });
        f.blocks[0].term = Some(Terminator::Return {
            lo: Some(ValueId(2)), hi: None, more: vec![],
        });
        NativeBody { name: "arbitrary,name<int>".into(), entry: None, mir: f }
    }

    fn split_checked() -> NativeBody {
        let mut body = binary(MirTy::I64, Bin::Add);
        let f = &mut body.mir;
        f.types.extend([MirTy::Bool, MirTy::I64, MirTy::I64]);
        f.params.push(ValueId(3));
        f.blocks[0].term = Some(Terminator::Br {
            cond: ValueId(3), taken: BlockId(1), not_taken: BlockId(2),
        });
        // Destinations deliberately out of numeric order.
        for (block, id) in [(1, 5), (2, 4)] {
            let mut b = MirBlock::new(BlockId(block));
            let dest = ValueId(id);
            b.insts.push(if block == 1 {
                MirInst::Unary { dest, op: MirUnaryOp::Neg, src: ValueId(2) }
            } else {
                MirInst::Bin {
                    dest, op: Bin::Div, ty: MirTy::I64, lhs: ValueId(2), rhs: ValueId(0),
                }
            });
            b.term = Some(Terminator::Return { lo: Some(dest), hi: None, more: vec![] });
            f.blocks.push(b);
        }
        body
    }

    // do { x = x + 1 } while x < 4; return x. The checked version
    // reuses one status site on every iteration, including a first-step
    // overflow when entered with i64::MAX.
    fn counting_loop(ty: MirTy) -> NativeBody {
        let mut f = MirFunc::new("counting_loop");
        let number = |v: i64| if ty == MirTy::I64 { MirConst::I64(v) }
            else { MirConst::F64((v as f64).to_bits()) };
        f.params = vec![ValueId(0)];
        f.ret_ty = Some(ty);
        f.types = vec![ty, ty, ty, ty, ty, MirTy::Bool];
        f.blocks[0].insts = vec![
            MirInst::Const { dest: ValueId(1), c: number(1) },
            MirInst::Const { dest: ValueId(2), c: number(4) },
        ];
        f.blocks[0].term = Some(Terminator::Jump { dest: BlockId(1) });
        let mut header = MirBlock::new(BlockId(1));
        header.insts = vec![
            MirInst::Phi {
                dest: ValueId(3), ty, args: vec![(BlockId(0), ValueId(0)), (BlockId(1), ValueId(4))],
            },
            MirInst::Bin { dest: ValueId(4), ty, op: Bin::Add, lhs: ValueId(3), rhs: ValueId(1) },
            MirInst::Cmp {
                dest: ValueId(5), ty, op: compiler::native_mir::MirCmpOp::Lt,
                lhs: ValueId(4), rhs: ValueId(2),
            },
        ];
        header.term = Some(Terminator::Br {
            cond: ValueId(5), taken: BlockId(1), not_taken: BlockId(2),
        });
        let mut exit = MirBlock::new(BlockId(2));
        exit.term = Some(Terminator::Return { lo: Some(ValueId(4)), hi: None, more: vec![] });
        f.blocks.extend([header, exit]);
        NativeBody { name: "counting_loop".into(), entry: None, mir: f }
    }

    #[test]
    fn only_unpolled_package_accepts_repeated_phi_iterations_and_checked_sites() {
        let bodies = [counting_loop(MirTy::I64), counting_loop(MirTy::F64)];
        assert!(!typed::live_calls::safe(&bodies[1].mir));
        for i in 0..2 {
            let error = compile_checked_package_group(&bodies, &[i], "x86_64", false).unwrap_err();
            assert!(error.contains("forward branches"), "{error}");
            compile_unpolled_checked_package_group(&bodies, &[i], "x86_64", false).unwrap();
        }
        assert!(compile_leaves(&bodies, &[0, 1], "x86_64", true).unwrap().iter().all(Result::is_err));
        assert!(compile_package_leaves(&bodies, &[0, 1], "x86_64", true).unwrap().iter().all(Result::is_err));
        for arch in leaf_batch::TARGETS.map(|target| target.arch) {
            for optimize in [false, true] {
                let leaves = compile_unpolled_package_leaves(&bodies, &[0, 1], arch, optimize).unwrap();
                assert_eq!(leaves[0].as_ref().unwrap().sites, [ValueId(4)]);
                assert!(leaves[1].as_ref().unwrap().sites.is_empty());
                assert!(leaves.iter().all(|leaf| !leaf.as_ref().unwrap().code.bytes.is_empty()));
            }
        }
    }

    #[test]
    fn unpolled_still_rejects_entry_edges_and_bad_phi_inputs() {
        let mut missing = counting_loop(MirTy::I64);
        let mut wrong_edge = counting_loop(MirTy::I64);
        for (body, id) in [(&mut missing, 6), (&mut wrong_edge, 4)] {
            body.mir.types.push(MirTy::I64);
            let MirInst::Phi { args, .. } = &mut body.mir.blocks[1].insts[0] else { unreachable!() };
            args[0].1 = ValueId(id);
            body.mir.verify().unwrap();
        }
        let mut jump = split_checked();
        jump.mir.blocks[1].term = Some(Terminator::Jump { dest: BlockId(0) });
        let mut branch = split_checked();
        branch.mir.blocks[2].term = Some(Terminator::Br {
            cond: ValueId(3), taken: BlockId(2), not_taken: BlockId(0),
        });
        let mut parallel = counting_loop(MirTy::I64);
        parallel.mir.blocks[1].term = Some(Terminator::Br {
            cond: ValueId(5), taken: BlockId(1), not_taken: BlockId(1),
        });
        let MirInst::Phi { args, .. } = &mut parallel.mir.blocks[1].insts[0] else { unreachable!() };
        args.push((BlockId(1), ValueId(1)));
        parallel.mir.verify().unwrap();
        let bodies = [missing, wrong_edge, jump, branch, parallel];
        for i in 0..bodies.len() {
            assert!(compile_unpolled_checked_package_group(&bodies, &[i], "x86_64", true).is_err());
        }
        let results = compile_unpolled_package_leaves(&bodies, &[0, 1, 2, 3, 4], "x86_64", true).unwrap();
        assert!(results.iter().all(Result::is_err));
    }

    fn pair_body(low: MirTy, high: MirTy, checked: bool) -> NativeBody {
        let mut f = MirFunc::new("pair");
        f.params = (0..4).map(ValueId).collect();
        f.types = vec![MirTy::I64, MirTy::I64, low, high];
        f.ret_ty = Some(low);
        f.ret_hi_ty = Some(high);
        if checked {
            f.types.push(MirTy::I64);
            f.blocks[0].insts.push(MirInst::Bin {
                dest: ValueId(4), op: Bin::Add, ty: MirTy::I64, lhs: ValueId(0), rhs: ValueId(1),
            });
        }
        f.blocks[0].term = Some(Terminator::Return {
            lo: Some(ValueId(2)), hi: Some(ValueId(3)), more: vec![],
        });
        two_slot(NativeBody { name: "pair".into(), entry: None, mir: f })
    }

    #[test]
    fn package_pairs_share_word_conversions_and_only_checked_pairs_enable_stores() {
        let ordinary = pair_body(MirTy::F64, MirTy::Bool, false);
        let checked = pair_body(MirTy::F64, MirTy::Bool, true);
        let archive = typed::Group::encode(std::slice::from_ref(&ordinary), false, false,
            &Default::default(), "x86_64", true).unwrap();
        assert_eq!(&archive.words[7..10], &[7, 5, 3]); // Public archive keeps F64.
        let direct = typed::Group::encode_verified_leaves(&[&ordinary], vec![false], "x86_64", true).unwrap();
        assert_eq!(direct.words[3] & (134217728 | 32), 0);
        assert_eq!(&direct.words[7..], &[
            7, 3, 3, 4, 3, 3, 5, 1, 1, 4,
            73, 2, 72, 3, 70, 5, 6, 4, 6, 1, 7,
        ]);
        let status = typed::Group::encode_verified_leaves(&[&checked], vec![true], "x86_64", true).unwrap();
        assert_eq!(status.words[3] & (134217728 | 32), 134217728 | 32);
        assert_eq!(&status.words[7..], &[
            7, 3, 3, 5, 3, 3, 5, 1, 3, 1, 7,
            99, 20, 0, 1, 4, -2, 73, 2, 72, 3, 70, 7,
            91, 4, 0, 8, 1, 3, 0, 6, 6, 10, 1, 11,
        ]);
    }

    #[test]
    fn only_package_functions_accepts_scalar_pairs_and_checked_pair_loops() {
        let mut bodies = Vec::new();
        for lo in [MirTy::I64, MirTy::Bool, MirTy::F64] {
            for hi in [MirTy::I64, MirTy::Bool, MirTy::F64] {
                bodies.push(pair_body(lo, hi, false));
                bodies.push(pair_body(lo, hi, true));
            }
        }
        let mut looping = counting_loop(MirTy::I64);
        looping.mir.ret_hi_ty = Some(MirTy::I64);
        looping.mir.blocks[2].term = Some(Terminator::Return {
            lo: Some(ValueId(4)), hi: Some(ValueId(3)), more: vec![],
        });
        bodies.push(two_slot(looping));
        let ids: Vec<_> = (0..bodies.len()).collect();
        assert!(!typed::live_calls::safe(&bodies[0].mir));
        assert!(compile_leaves(&bodies, &ids, "x86_64", true).unwrap().iter().all(Result::is_err));
        assert!(compile_package_leaves(&bodies, &ids, "x86_64", true).unwrap().iter().all(Result::is_err));
        assert!(compile_unpolled_package_leaves(&bodies, &ids, "x86_64", true).unwrap().iter().all(Result::is_err));
        for arch in leaf_batch::TARGETS.map(|target| target.arch) {
            for optimize in [false, true] {
                let results = compile_package_functions(&bodies, &ids, arch, optimize).unwrap();
                for (i, result) in results.into_iter().enumerate() {
                    let leaf = result.unwrap();
                    assert!(!leaf.code.bytes.is_empty());
                    if i % 2 == 1 || i == 18 {
                        assert_eq!(leaf.sites, [ValueId(4)]);
                    } else {
                        assert!(leaf.sites.is_empty());
                    }
                }
            }
        }
    }

    #[test]
    fn wide_results_require_opt_in_and_reserve_exactly_one_buffer_argument() {
        let mut bodies = Vec::new();
        for checked in [false, true] {
            let mut wide = pair_body(MirTy::Bool, MirTy::F64, checked);
            let f = &mut wide.mir;
            let n = compiler::native_mir::MAX_CALL_RET_MORE;
            f.ret_more_tys = vec![MirTy::I64; n];
            f.blocks[0].term = Some(Terminator::Return {
                lo: Some(ValueId(2)), hi: Some(ValueId(3)), more: vec![ValueId(0); n],
            });
            assert_eq!(package_output_words(f, checked), n + usize::from(checked));
            assert!(eligible(&wide, Mode::Functions).is_err());
            assert!(eligible(&wide, Mode::Group).is_err());
            bodies.push(wide);
        }
        let mut large = bodies[0].clone();
        large.mir.types.resize(256, MirTy::I64);
        large.mir.params.extend((4..255).map(ValueId));
        assert!(eligible(&large, Mode::Results).is_ok());
        large.mir.params.push(ValueId(255));
        assert!(eligible(&large, Mode::Results).unwrap_err().contains("255"));
        bodies.push(large);
        for target in leaf_batch::TARGETS {
            let results = compile_package_results(&bodies, &[0, 2, 1], target.arch, true).unwrap();
            assert!(results[0].as_ref().unwrap().sites.is_empty());
            assert!(results[1].is_err());
            assert_eq!(results[2].as_ref().unwrap().sites, [ValueId(4)]);
        }
    }

    #[test]
    fn result_groups_forward_all_fields_across_block_edges_with_a_separate_output() {
        use compiler::native_mir::{Label, MAX_CALL_RET_MORE};
        for n in [0, 1, MAX_CALL_RET_MORE] {
            let mut callee = pair_body(MirTy::F64, MirTy::Bool, false);
            callee.entry = Some(Label(7));
            let f = &mut callee.mir;
            let fields: Vec<_> = (0..n).map(|i| ValueId((i % 4) as u32)).collect();
            f.ret_more_tys = fields.iter().map(|&v| f.ty(v)).collect();
            f.blocks[0].term = Some(Terminator::Return {
                lo: Some(ValueId(2)), hi: Some(ValueId(3)), more: fields,
            });
            let mut caller = callee.clone();
            caller.entry = None;
            let g = &mut caller.mir;
            let more: Vec<_> = (6..6 + n as u32).map(ValueId).collect();
            g.types.extend([MirTy::F64, MirTy::Bool]);
            g.types.extend_from_slice(&g.ret_more_tys);
            g.blocks[0].insts.push(MirInst::Call {
                target: Label(7), args: g.params.clone(), dest: ValueId(4),
                dest_hi: Some(ValueId(5)), dest_more: more.clone(),
            });
            g.blocks[0].term = Some(Terminator::Jump { dest: BlockId(1) });
            let mut exit = MirBlock::new(BlockId(1));
            exit.term = Some(Terminator::Return {
                lo: Some(ValueId(4)), hi: Some(ValueId(5)), more,
            });
            g.blocks.push(exit);
            let bodies = [caller, callee];
            assert!(compile_package_group(&bodies, &[0, 1], "x86_64", false).is_err());
            assert!(eligible(&bodies[0], Mode::Results).is_err());
            for target in leaf_batch::TARGETS {
                for optimize in [false, true] {
                    let group = compile_package_result_group(&bodies, &[1, 0], target.arch, optimize).unwrap();
                    assert_eq!(group.offsets.len(), 2);
                    assert!(group.offsets[1] > 0 && group.offsets[1] < group.bytes.len());
                }
            }
        }
    }

    #[test]
    fn checked_pair_reserves_one_argument_and_requires_both_fields() {
        let mut body = pair_body(MirTy::I64, MirTy::I64, true);
        body.mir.types.resize(257, MirTy::I64);
        body.mir.params.extend((5..256).map(ValueId));
        assert!(eligible(&body, Mode::Functions).is_ok());
        body.mir.params.push(ValueId(256));
        assert!(eligible(&body, Mode::Functions).unwrap_err().contains("255"));
        body.mir.params.pop();
        body.mir.blocks[0].term = Some(Terminator::Return {
            lo: Some(ValueId(2)), hi: None, more: vec![],
        });
        assert!(eligible(&body, Mode::Functions).is_err());
    }

    #[test]
    fn checked_pair_counts_phis_and_live_ins_before_batching() {
        let mut body = pair_body(MirTy::I64, MirTy::I64, true);
        let f = &mut body.mir;
        f.blocks[0].term = Some(Terminator::Jump { dest: BlockId(1) });
        let mut exit = MirBlock::new(BlockId(1));
        // 255 phis plus one live input already use every argument.
        for _ in 0..255 {
            let dest = ValueId(f.types.len() as u32);
            f.types.push(MirTy::I64);
            exit.insts.push(MirInst::Phi {
                dest, ty: MirTy::I64, args: vec![(BlockId(0), ValueId(4))],
            });
        }
        exit.term = Some(Terminator::Return {
            lo: Some(ValueId(0)), hi: Some(ValueId(5)), more: vec![],
        });
        f.blocks.push(exit);
        let mut bodies = [body, binary(MirTy::I64, Bin::Xor)];
        let results = compile_package_functions(&bodies, &[0, 1], "x86_64", true).unwrap();
        assert!(results[0].as_ref().unwrap_err().contains("256 block arguments"));
        assert!(results[1].is_ok());
        bodies[0].mir.blocks[1].insts.pop();
        assert!(eligible(&bodies[0], Mode::Functions).is_ok());
    }

    #[test]
    fn borrowed_leaf_batches_match_detached_bodies_with_duplicate_labels_and_requests() {
        let mut checked = split_checked();
        let mut plain = binary(MirTy::I64, Bin::Xor);
        checked.entry = Some(compiler::native_mir::Label(42));
        plain.entry = checked.entry;
        let selected = [&checked, &plain, &checked];
        let status: Vec<_> = selected.iter()
            .map(|body| !eligible(body, Mode::Package).unwrap().is_empty()).collect();
        // Reproduce the previous detached group as an independent reference.
        let detached: Vec<_> = selected.iter().enumerate().map(|(i, body)| NativeBody {
            name: format!("leaf_{i}"), entry: None, mir: body.mir.clone(),
        }).collect();
        let mut options = typed::Imports::default();
        options.guard_status = status.clone();
        let reference = typed::Group::encode(&detached, false, false, &options, "x86_64", true).unwrap();
        let group = typed::Group::encode_verified_leaves(&selected, status, "x86_64", true).unwrap();
        assert_eq!(group.words, reference.words);
        let leaves = compile_package_leaves(&[plain, checked], &[1, 0, 1], "x86_64", true).unwrap();
        assert_eq!(leaves[0].as_ref().unwrap().code.bytes, leaves[2].as_ref().unwrap().code.bytes);
        assert!(leaves[1].as_ref().unwrap().sites.is_empty());
    }

    #[test]
    fn guard_status_wire_sites_and_success_pairs_are_local_to_package_leaves() {
        let mut body = split_checked();
        body.name = "checked".into();
        let ordinary = typed::Imports::default();
        let old = typed::Group::encode(std::slice::from_ref(&body), false, false, &ordinary, "x86_64", false).unwrap();
        assert_eq!(old.words[2], 11);
        assert_eq!(old.words[3] & 134217728, 0);
        assert!(old.words.windows(6).any(|w| w == [99, 20, 0, 1, 2, -1]));
        let mut options = ordinary;
        options.guard_status = vec![true];
        let encoded = typed::Group::encode(&[body], false, false, &options, "x86_64", true).unwrap();
        assert_eq!(encoded.words[2], 28);
        assert_eq!(encoded.words[3], 1 | 2 | 4 | 1024 | 134217728);
        assert_eq!(&encoded.words[5..10], &[1, 0, 7, 3, 3]);
        let pairs = encoded.words.windows(8).filter(|w| {
            w[..4] == [1, 3, 0, 6] && w[6] == 1 && w[7] == w[5] + 1
        });
        assert_eq!(pairs.count(), 2);
        let sites = encoded.words.windows(6)
            .filter(|w| w[0] == 99 && w[5] == -2)
            .map(|w| (w[1], w[4])).collect::<Vec<_>>();
        assert_eq!(sites, [(20, 2), (21, 5), (41, 4)]);

        let power = binary(MirTy::I64, Bin::Pow);
        let group = typed::Group::encode(&[power], false, false, &options, "aarch64", false).unwrap();
        assert_eq!(group.words[2], 28);
        assert_eq!(group.words[3], encoded.words[3] | 2048);
        assert!(group.words.windows(6).any(|w| w == [99, 100, 0, 1, 2, -2]));
    }

    #[test]
    fn package_checked_results_preserve_signed_zero_nan_and_boolean_words() {
        // The checked subtraction may fail even though its value is unused.
        // Only the normal return path converts the actual result to a word.
        let mut bodies = Vec::new();
        for c in [
            MirConst::F64((-0.0_f64).to_bits()), MirConst::F64(0x7ff8000000000042),
            MirConst::Bool(false), MirConst::Bool(true),
        ] {
            let mut body = binary(MirTy::I64, Bin::Sub);
            body.mir.types.push(c.ty());
            body.mir.ret_ty = Some(c.ty());
            body.mir.blocks[0].insts.push(MirInst::Const { dest: ValueId(3), c });
            body.mir.blocks[0].term = Some(Terminator::Return {
                lo: Some(ValueId(3)), hi: None, more: vec![],
            });
            let mut options = typed::Imports::default();
            options.guard_status = vec![true];
            let group = typed::Group::encode(std::slice::from_ref(&body), false, false, &options, "x86_64", false).unwrap();
            assert_eq!(&group.words[7..10], &[7, 3, 3]); // Pair(I64, I64)
            match c {
                MirConst::F64(bits) => assert!(group.words.ends_with(&[
                    1, 5, bits as i64, 73, 3, 1, 3, 0, 6, 4, 5, 1, 6,
                ])),
                MirConst::Bool(flag) => assert!(group.words.ends_with(&[
                    1, 1, i64::from(flag), 72, 3, 70, 4, 1, 3, 0, 6, 5, 6, 1, 7,
                ])),
                _ => unreachable!(),
            }
            bodies.push(body);
        }
        let ids = [0, 1, 2, 3];
        assert!(compile_leaves(&bodies, &ids, "x86_64", true).unwrap().iter().all(Result::is_err));
        for arch in leaf_batch::TARGETS.map(|target| target.arch) {
            for optimize in [false, true] {
                let leaves = compile_package_leaves(&bodies, &ids, arch, optimize).unwrap();
                for leaf in leaves {
                    let leaf = leaf.unwrap();
                    assert_eq!(leaf.sites, [ValueId(2)]);
                    assert!(!leaf.code.bytes.is_empty());
                }
            }
        }
    }

    #[test]
    fn package_checked_rejects_malformed_arithmetic_and_unsafe_bodies() {
        let mut malformed = binary(MirTy::I64, Bin::Add);
        malformed.mir.types[0] = MirTy::F64;
        let mut cycle = split_checked();
        cycle.mir.blocks[2].term = Some(Terminator::Jump { dest: BlockId(2) });
        let mut call = binary(MirTy::I64, Bin::Add);
        call.mir.types.push(MirTy::I64);
        call.mir.blocks[0].insts.push(MirInst::Call {
            dest: ValueId(3), target: compiler::native_mir::Label(99),
            args: vec![ValueId(2)], dest_hi: None, dest_more: vec![],
        });
        let rejected = [malformed, cycle, call, binary(MirTy::F64, Bin::Pow)];
        let result = compile_package_leaves(&rejected, &[0, 1, 2, 3], "aarch64", true).unwrap();
        assert!(result.iter().all(Result::is_err));
    }

    #[test]
    fn package_checked_and_ordinary_leaves_share_a_batch_without_changing_native_mir() {
        let mut bodies = vec![split_checked(), binary(MirTy::F64, Bin::Div), binary(MirTy::I64, Bin::Xor)];
        for op in [Bin::Add, Bin::Sub, Bin::Mul, Bin::Div, Bin::Rem, Bin::Shl, Bin::Shr, Bin::Pow] {
            bodies.push(binary(MirTy::I64, op));
        }
        let requests: Vec<_> = (0..bodies.len()).collect();
        let raw = compile_leaves(&bodies, &requests, "x86_64", false).unwrap();
        for (i, item) in raw.iter().enumerate() {
            assert_eq!(item.is_ok(), i == 1 || i == 2);
        }
        for arch in leaf_batch::TARGETS.map(|target| target.arch) {
            for optimize in [false, true] {
                let results = compile_package_leaves(&bodies, &requests, arch, optimize).unwrap();
                for (i, result) in results.into_iter().enumerate() {
                    let leaf = result.unwrap();
                    assert!(!leaf.code.bytes.is_empty());
                    match i {
                        0 => assert_eq!(leaf.sites, [ValueId(2), ValueId(5), ValueId(4)]),
                        1 | 2 => assert!(leaf.sites.is_empty()),
                        _ => assert_eq!(leaf.sites, [ValueId(2)]),
                    }
                }
            }
        }
        assert!(bodies.iter().all(|b| b.mir.ret_hi_ty.is_none()));
        assert_eq!(bodies[0].mir.types.len(), 6);
    }

    #[test]
    fn refuses_incompatible_conventions_effects_and_unverified_bodies() {
        let ordinary = binary(MirTy::I64, Bin::Xor);
        let mut cases = vec![
            binary(MirTy::I64, Bin::Add), // checked, may report an overflow
            binary(MirTy::I64, Bin::Div),
        ];
        for change in [
            |f: &mut MirFunc| f.debug_keep = true,
            |f: &mut MirFunc| f.keep_lines = true,
            |f: &mut MirFunc| f.opaque_words = true,
            |f: &mut MirFunc| f.types[0] = MirTy::HeapRef,
            |f: &mut MirFunc| f.ret_ty = Some(MirTy::HeapRef),
            |f: &mut MirFunc| f.params[0] = ValueId(100),
            |f: &mut MirFunc| f.ret_hi_ty = Some(MirTy::I64),
            |f: &mut MirFunc| f.homes.push(MirTy::I64),
            |f: &mut MirFunc| f.blocks[0].term = None,
        ] {
            let mut body = ordinary.clone();
            change(&mut body.mir);
            cases.push(body);
        }
        let requests: Vec<_> = (0..=cases.len()).collect(); // also an invalid index
        let output = compile_leaves(&cases, &requests, "x86_64", false).unwrap();
        assert_eq!(output.len(), requests.len());
        for refusal in output { assert!(!refusal.unwrap_err().is_empty()); }
        assert!(compile_leaves(&[ordinary], &[0], "x86_64-windows", true).is_err());
    }

    #[test]
    fn booleans_cross_register_and_stack_argument_boundaries() {
        let mut stack = binary(MirTy::Bool, Bin::BitAnd);
        let f = &mut stack.mir;
        f.params = (0..9).map(ValueId).collect();
        f.types = vec![MirTy::Bool; 10];
        f.blocks[0].insts[0] = MirInst::Bin {
            dest: ValueId(9), ty: MirTy::Bool, op: Bin::BitAnd, lhs: ValueId(0), rhs: ValueId(8),
        };
        f.blocks[0].term = Some(Terminator::Return {
            lo: Some(ValueId(9)), hi: None, more: vec![],
        });
        let mut mixed = binary(MirTy::I64, Bin::Xor);
        let f = &mut mixed.mir;
        f.types[2] = MirTy::Bool;
        f.ret_ty = Some(MirTy::Bool);
        f.blocks[0].insts[0] = MirInst::Cmp {
            dest: ValueId(2), ty: MirTy::I64, op: compiler::native_mir::MirCmpOp::Lt,
            lhs: ValueId(0), rhs: ValueId(1),
        };
        let bodies = [binary(MirTy::Bool, Bin::BitOr), stack, mixed];
        for arch in leaf_batch::TARGETS.map(|target| target.arch) {
            for optimize in [false, true] {
                let results = compile_leaves(&bodies, &[0, 1, 2], arch, optimize).unwrap();
                assert_eq!(results.len(), 3);
                for result in results { assert!(!result.unwrap().bytes.is_empty()); }
            }
        }
    }

    #[test]
    fn batches_limit_value_count_without_refusing_large_bodies() {
        let mut bodies = [binary(MirTy::I64, Bin::Xor), binary(MirTy::I64, Bin::Add)];
        bodies[1].mir.types.resize(1024, MirTy::I64);
        assert_eq!(batch_len(&bodies, &[0; 129]), 128);
        assert_eq!(batch_len(&bodies, &[1; 128]), 16);
        bodies[1].mir.types.resize(16_385, MirTy::I64);
        assert_eq!(batch_len(&bodies, &[1, 0]), 1);
        assert_eq!(batch_len(&bodies, &[0, usize::MAX, 1]), 2);
    }

    #[test]
    fn crosses_batch_boundary_without_disturbing_the_calling_threads_runtime() {
        let mut caller = bridge::Backend::new().unwrap();
        let bodies = [binary(MirTy::I64, Bin::Xor), binary(MirTy::I64, Bin::Mul)];
        let mut requests = [1; 129];
        requests[0] = 0;
        requests[128] = 0;
        let results = compile_leaves(&bodies, &requests, "x86_64", false).unwrap();
        assert_eq!(results[0].as_ref().unwrap().bytes, results[128].as_ref().unwrap().bytes);
        assert!(results[1..128].iter().all(Result::is_err));
        let mut original = bodies[0].clone();
        original.name = "original".into();
        caller.compile_typed(&[original], None, "x86_64", "", false, false, 0, &Default::default()).unwrap();
    }

    #[test]
    fn spill_stack_bound_is_per_leaf_in_a_packed_batch() {
        let mut f = MirFunc::new("pressure");
        f.types = vec![MirTy::I64; 64];
        f.params = (0..64).map(ValueId).collect();
        // Keep every first-round result live at once, forcing spills even
        // on targets that can read stack arguments directly.
        let mut inputs = f.params.clone();
        while inputs.len() > 1 {
            inputs = inputs.chunks_exact(2).map(|pair| {
                let dest = ValueId(f.types.len() as u32);
                f.types.push(MirTy::I64);
                f.blocks[0].insts.push(MirInst::Bin {
                    dest, ty: MirTy::I64, op: Bin::Xor, lhs: pair[0], rhs: pair[1],
                });
                dest
            }).collect();
        }
        f.ret_ty = Some(MirTy::I64);
        f.blocks[0].term = Some(Terminator::Return { lo: Some(inputs[0]), hi: None, more: vec![] });
        let pressure = NativeBody { name: f.name.clone(), entry: None, mir: f };
        let bodies = [binary(MirTy::I64, Bin::Xor), pressure];
        for target in leaf_batch::TARGETS {
            let batch = compile_leaves(&bodies, &[0, 1, 0], target.arch, false).unwrap();
            let depth = |i: usize| batch[i].as_ref().unwrap().stack_bytes;
            assert!(depth(1) > depth(0), "{}", target.arch);
            assert_eq!(depth(0), depth(2));
        }
    }

    #[test]
    fn mixed_batch_emits_only_requested_safe_bodies_in_request_order() {
        let bodies = [
            binary(MirTy::I64, Bin::Xor),
            binary(MirTy::I64, Bin::Mul),
            binary(MirTy::F64, Bin::Mul),
        ];
        for arch in leaf_batch::TARGETS.map(|target| target.arch) {
            for optimize in [false, true] {
                let results = compile_leaves(&bodies, &[2, 1, 0, 2], arch, optimize).unwrap();
                assert_eq!(results.len(), 4);
                assert!(results[1].is_err());
                for i in [0, 2, 3] {
                    let leaf = results[i].as_ref().unwrap();
                    assert!(!leaf.bytes.is_empty());
                    assert_eq!(leaf.align, 16);
                    let minimum = if arch == "x86_64" { 8 } else { 0 };
                    assert!((minimum..=256).contains(&leaf.stack_bytes));
                }
                let bytes = |i: usize| &results[i].as_ref().unwrap().bytes;
                assert_eq!(bytes(0), bytes(3));
                assert_ne!(bytes(0), bytes(2));
            }
        }
    }
}
