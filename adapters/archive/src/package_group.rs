//! A closed group can move as one unit. Its calls bind to other entries in
//! the same byte buffer, with no dependence on a loader or runtime imports.
use super::{Mode, NativeBody, bridge, eligible, leaf_batch, on_worker, typed};
use compiler::native_mir::ValueId;
use std::collections::HashSet;

/// Position-independent Linux machine code. Copy the entire buffer to a
/// base aligned to `align`; entry `i` starts at base + `offsets[i]`.
#[derive(Debug)]
pub struct PackageGroup {
    pub bytes: Vec<u8>,
    pub align: u64,
    /// In request order, independent of call order and original labels.
    pub offsets: Vec<usize>,
    /// Conservative bound on additional stack needed at each entry, in request order.
    /// Includes transitive callees and the x86-64 CALL return address.
    /// The caller must separately reserve its own outgoing argument area.
    pub stack_bytes: Vec<usize>,
}

/// Compile a nonempty, closed acyclic group of scalar functions. All direct
/// callees must be among the selected indices, with exact argument and result
/// types. The ordinary ABI and host obligations of [crate::compile_leaves]
/// apply at every entry, including internal calls. No polls, stack-limit
/// checks or runtime instrumentation are inserted at those calls.
/// Supports Linux x86_64, aarch64, riscv64 and riscv64+v.
pub fn compile_package_group(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool,
) -> Result<PackageGroup, String> {
    compile_group(bodies, indices, arch, optimize, Mode::Group)
}

/// Like [compile_package_group], with the nontrapping multi-result ABI of
/// [crate::compile_package_results]. A host calling a wide entry must append
/// a pointer to [crate::package_output_words] aligned words (checked = false).
/// Internal calls supply their own storage. All calls must agree on the
/// number, order and scalar type of every result field.
pub fn compile_package_result_group(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool,
) -> Result<PackageGroup, String> {
    compile_group(bodies, indices, arch, optimize, Mode::ResultGroup)
}

/// Like [compile_package_result_group], but checked arithmetic is allowed.
/// Every entry returns (value bits, 0) or (site, nonzero reason), including
/// entries with no local checks. For results after the first, append a
/// pointer to [crate::package_output_words] writable I64s (checked = true).
/// Failed calls propagate immediately, leaving caller output untouched.
/// Use [package_failure_site] to identify the originating instruction.
pub fn compile_checked_package_group(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool,
) -> Result<PackageGroup, String> {
    compile_group(bodies, indices, arch, optimize, Mode::CheckedGroup { allow_loops: false })
}

/// Like [compile_checked_package_group], allowing loops inside each body.
/// The host must prove no loop needs a cancellation, GC, stack or other
/// runtime poll. The call graph must still be acyclic. As for individual
/// [crate::compile_unpolled_package_leaves], edges into entry are rejected.
pub fn compile_unpolled_checked_package_group(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool,
) -> Result<PackageGroup, String> {
    compile_group(bodies, indices, arch, optimize, Mode::CheckedGroup { allow_loops: true })
}

/// Decode a failure from [compile_checked_package_group] using the original
/// selection order. Returns the index in the input body array and the MIR
/// destination, or None for an out-of-range selection index. The caller must
/// first check that the reason is nonzero. Zero is a valid site.
pub fn package_failure_site(indices: &[usize], site: i64) -> Option<(usize, ValueId)> {
    let position = ((site as u64) >> 32) as usize;
    indices.get(position).map(|&index| (index, ValueId(site as u32)))
}

fn compile_group(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool, mode: Mode,
) -> Result<PackageGroup, String> {
    leaf_batch::target(arch)?;
    if indices.is_empty() { return Err("empty package group".into()); }
    on_worker(|| {
        let mut seen = HashSet::with_capacity(indices.len());
        let mut selected = Vec::with_capacity(indices.len());
        for &id in indices {
            let body = bodies.get(id).ok_or_else(|| format!("unknown body index {id}"))?;
            if !seen.insert(id) { return Err(format!("duplicate body index {id}")); }
            eligible(body, mode).map_err(|e| format!("{}: {e}", body.name))?;
            selected.push(body);
        }
        drop(seen);
        let group = if matches!(mode, Mode::CheckedGroup { .. }) {
            typed::Group::encode_checked_group(&selected, arch, optimize)?
        } else {
            typed::Group::encode_closed(&selected, arch, optimize)?
        };
        let (bytes, entries) = bridge::Backend::new()?.compile_group(group, selected.len(), arch, optimize)?;
        from_entries(bytes, &entries, arch)
    })
}

fn from_entries(bytes: Vec<u8>, entries: &[(i64, i64)], arch: &str) -> Result<PackageGroup, String> {
    let x86 = arch == "x86_64";
    if entries.is_empty() || entries[0].0 != 0 || (!x86 && bytes.len() % 4 != 0) {
        return Err(format!("invalid {arch} group boundary"));
    }
    let mut offsets = Vec::with_capacity(entries.len());
    let mut stack_bytes = Vec::with_capacity(entries.len());
    for (i, &(raw, depth)) in entries.iter().enumerate() {
        let offset = usize::try_from(raw).map_err(|_| format!("missing group entry {i}"))?;
        if offset >= bytes.len() || offset % 16 != 0 || offsets.last().is_some_and(|&o| o >= offset) {
            return Err(format!("invalid group entry {i} at {offset}"));
        }
        let stack = usize::try_from(depth).ok().filter(|&s| !x86 || s >= 8)
            .ok_or_else(|| format!("invalid stack usage for group entry {i}: {depth}"))?;
        offsets.push(offset);
        stack_bytes.push(stack);
    }
    Ok(PackageGroup { bytes, offsets, stack_bytes, align: 16 })
}

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::{
        Label, MirBinOp as Bin, MirFunc, MirInst, MirTy as Ty, Terminator, ValueId,
    };

    fn make(label: u32, ty: Ty, calls: &[u32]) -> NativeBody {
        let mut f = MirFunc::new("group");
        f.types = vec![ty];
        f.ret_ty = Some(ty);
        f.params = vec![ValueId(0)];
        let mut value = ValueId(0);
        for &target in calls {
            let dest = ValueId(f.types.len() as u32);
            f.types.push(ty);
            f.blocks[0].insts.push(MirInst::Call {
                dest, target: Label(target), args: vec![value], dest_hi: None, dest_more: vec![],
            });
            value = dest;
        }
        f.blocks[0].term = Some(Terminator::Return { lo: Some(value), hi: None, more: vec![] });
        NativeBody { name: "same,name".into(), entry: Some(Label(label)), mir: f }
    }

    #[test]
    fn failure_sites_use_selection_order_and_the_whole_destination_id() {
        let indices = [17, 5, 90];
        assert_eq!(package_failure_site(&indices, 0), Some((17, ValueId(0))));
        assert_eq!(package_failure_site(&indices, 0x1_ffff_ffff), Some((5, ValueId(u32::MAX))));
        assert_eq!(package_failure_site(&indices, 0x2_0000_0001), Some((90, ValueId(1))));
        assert_eq!(package_failure_site(&indices, 3 << 32), None);
        assert_eq!(package_failure_site(&indices, -1), None);
    }

    #[test]
    fn group_metadata_requires_valid_offsets_and_a_stack_bound_per_entry() {
        for arch in leaf_batch::TARGETS.map(|target| target.arch) {
            let decode = |entries: &[(i64, i64)]| from_entries(vec![0; 48], entries, arch);
            let group = decode(&[(0, 72), (32, 8)]).unwrap();
            assert_eq!(group.offsets, [0, 32]);
            assert_eq!(group.stack_bytes, [72, 8]);
            assert!(decode(&[]).is_err());
            assert!(decode(&[(16, 8)]).is_err());
            for offset in [-1, 0, 4, 48, i64::MAX] {
                assert!(decode(&[(0, 8), (offset, 8)]).is_err());
            }
            assert!(decode(&[(0, 8), (32, 8), (16, 8)]).is_err());
            assert!(decode(&[(0, 8), (16, -1)]).is_err());
            assert_eq!(decode(&[(0, 0)]).is_err(), arch == "x86_64");
            assert_eq!(from_entries(vec![0; 3], &[(0, 8)], arch).is_err(), arch != "x86_64");
        }
    }

    #[test]
    fn groups_bind_selected_indices_in_order_and_allow_repeated_edges() {
        for ty in [Ty::I64, Ty::F64, Ty::Bool] {
            let mut root = make(11, ty, &[22, 33, 22]);
            root.entry = None;
            let bodies = [
                root, make(22, ty, &[44]), make(33, ty, &[44]), make(44, ty, &[]),
                make(55, ty, &[55]), // outside the selection
            ];
            for arch in leaf_batch::TARGETS.map(|target| target.arch) {
                for optimize in [false, true] {
                    let group = compile_package_group(&bodies, &[1, 3, 0, 2], arch, optimize).unwrap();
                    let checked = compile_checked_package_group(&bodies, &[1, 3, 0, 2], arch, optimize).unwrap();
                    assert_eq!(checked.offsets.len(), 4);
                    assert!(checked.offsets.windows(2).all(|w| w[0] < w[1]));
                    assert_eq!(group.align, 16);
                    assert_eq!(group.offsets.len(), 4);
                    assert_eq!(group.offsets[0], 0);
                    assert!(group.offsets.windows(2).all(|w| w[0] < w[1]));
                    assert!(group.offsets.iter().all(|&o| o % 16 == 0 && o < group.bytes.len()));
                    // Request order: one-call body, leaf, root, one-call body.
                    // The root calls both siblings and one of them twice.
                    for package in [&group, &checked] {
                        let stack = &package.stack_bytes;
                        assert_eq!(stack.len(), 4);
                        let minimum = if arch == "x86_64" { 8 } else { 0 };
                        assert!((minimum..=256).contains(&stack[1]));
                        assert_eq!(stack[0], stack[3]);
                        assert!(stack[2] > stack[0] && stack[0] > stack[1], "{arch}: {stack:?}");
                    }
                }
            }
        }
    }

    #[test]
    fn rejects_unresolved_recursive_and_mismatched_calls_before_codegen() {
        let reject = |bodies: &[NativeBody], ids: &[usize], reason: &str| {
            for compile in [compile_package_group, compile_package_result_group, compile_checked_package_group] {
                let err = compile(bodies, ids, "x86_64", false).unwrap_err();
                assert!(err.contains(reason), "{err}");
            }
        };
        let one = make(1, Ty::I64, &[]);
        reject(&[], &[], "empty");
        reject(std::slice::from_ref(&one), &[1], "unknown body");
        reject(std::slice::from_ref(&one), &[0, 0], "duplicate body");
        reject(&[make(1, Ty::I64, &[]), make(1, Ty::I64, &[])], &[0, 1], "duplicate group label");
        reject(&[make(1, Ty::I64, &[2]), make(2, Ty::I64, &[])], &[0], "missing call target");
        reject(&[make(1, Ty::I64, &[1])], &[0], "recursive");
        reject(&[one, make(2, Ty::I64, &[3]), make(3, Ty::I64, &[2])], &[0, 1, 2], "recursive");
        for mutation in 0..3 {
            let mut f = make(1, Ty::I64, &[2]);
            match mutation {
                0 => f.mir.types[0] = Ty::Bool,
                1 => {
                    f.mir.types[1] = Ty::F64;
                    f.mir.ret_ty = Some(Ty::F64);
                }
                _ => {
                    let MirInst::Call { args, .. } = &mut f.mir.blocks[0].insts[0] else { unreachable!() };
                    args.clear();
                }
            }
            reject(&[f, make(2, Ty::I64, &[])], &[0, 1], "signature mismatch");
        }
        let mut trap = make(1, Ty::I64, &[]);
        trap.mir.types.push(Ty::I64);
        trap.mir.blocks[0].insts.push(MirInst::Bin {
            dest: ValueId(1), ty: Ty::I64, op: Bin::Add, lhs: ValueId(0), rhs: ValueId(0),
        });
        for compile in [compile_package_group, compile_package_result_group] {
            let err = compile(std::slice::from_ref(&trap), &[0], "x86_64", false).unwrap_err();
            assert!(err.contains("scalar package leaf"), "{err}");
        }
        compile_checked_package_group(&[trap], &[0], "x86_64", false).unwrap();
        let mut cycle = make(1, Ty::Bool, &[]);
        cycle.mir.blocks[0].term = Some(Terminator::Jump { dest: cycle.mir.entry });
        reject(&[cycle], &[0], "forward branches");
        let mut foreign = make(1, Ty::I64, &[]);
        foreign.mir.types.push(Ty::I64);
        foreign.mir.blocks[0].insts.push(MirInst::CallIndirect {
            dest: ValueId(1), callee: ValueId(0), args: vec![], pair: None, dicts: 0,
        });
        reject(&[foreign], &[0], "scalar package leaf");
        assert!(compile_package_group(&[make(1, Ty::I64, &[])], &[0], "unknown", false).is_err());
    }
}
