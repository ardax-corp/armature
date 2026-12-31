//! Optional mixed AOT backend for trusted, optimized Coil MIR.
//! Enable `leaves` without the default `cli` feature in a compiler host.
#![cfg(feature = "leaves")]

mod cleanup;
mod leaf_object;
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

use compiler::native_mir::{MirTy, NativeBody};

/// A complete function body with no relocations, data or unwind dependencies.
#[derive(Debug)]
pub struct Leaf {
    pub bytes: Vec<u8>,
    /// Required byte alignment of the first instruction.
    pub align: u64,
}

fn eligible(body: &NativeBody) -> Result<(), String> {
    let f = &body.mir;
    if f.debug_keep || f.keep_lines {
        return Err("requires debug or coverage instrumentation".into());
    }
    let scalar = |ty| matches!(ty, MirTy::I64 | MirTy::F64 | MirTy::Bool);
    if f.params.len() > 256 || !f.ret_ty.is_some_and(scalar)
        || f.ret_hi_ty.is_some() || !f.ret_more_tys.is_empty()
        || f.params.iter().any(|&p| !scalar(f.ty(p)))
    {
        return Err("expected I64/F64/Bool parameters and one I64/F64/Bool result".into());
    }
    f.verify()?;
    if !typed::live_calls::safe(f) {
        return Err("requires nontrapping scalar leaf MIR with forward branches only".into());
    }
    Ok(())
}

/// Compile candidates in request order, using "x86_64" or "aarch64" for
/// Linux ELF. The host must submit only ordinary platform ABI implementations,
/// excluding tail calling conventions, runtime entries, debugger stops,
/// stack checks and any body requiring extra instrumentation or unwind data.
/// The host remains responsible for entry wrappers and fallback on refusal.
///
/// I64 and F64 use their ordinary scalar ABI. Pass Bool as a normalized
/// I32 (0 or 1). For a Bool result only bit zero of the I32 is significant.
/// A host using I64 words must normalize inputs before narrowing and mask
/// results with 1 before widening. This also works with C `_Bool` callers.
///
/// The outer error denotes a target, runtime or object failure. Each inner
/// error declines only that request. No body is installed by this call.
pub fn compile_leaves(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool,
) -> Result<Vec<Result<Leaf, String>>, String> {
    if !matches!(arch, "x86_64" | "aarch64") {
        return Err(format!("unsupported Linux leaf target {arch:?}"));
    }
    if indices.is_empty() { return Ok(Vec::new()); }
    // libarmature attaches a Coil runtime to its calling thread. Never
    // replace an embedding runtime, even if entered from a Coil callback.
    std::thread::scope(|scope| {
        let worker = std::thread::Builder::new().spawn_scoped(scope, || {
            compile(bodies, indices, arch, optimize)
        }).map_err(|e| e.to_string())?;
        worker.join().map_err(|_| "Armature leaf worker panicked")?
    })
}

fn compile(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool,
) -> Result<Vec<Result<Leaf, String>>, String> {
    let mut backend = None;
    let mut results = Vec::with_capacity(indices.len());
    // Bound the lifetime of temporary MIR copies and object data. Use local
    // names independent of Coil paths, overloads, labels and duplicate requests.
    for batch in indices.chunks(128) {
        let mut selected = Vec::new();
        let mut slots = Vec::new();
        for &id in batch {
            let candidate = bodies.get(id).ok_or_else(|| format!("unknown body index {id}"))
                .and_then(|body| eligible(body).map(|()| body));
            match candidate {
                Err(reason) => results.push(Err(reason)),
                Ok(body) => {
                    slots.push(results.len());
                    results.push(Err(String::new()));
                    selected.push(NativeBody {
                        name: format!("leaf_{}", selected.len()), entry: None, mir: body.mir.clone(),
                    });
                }
            }
        }
        if selected.is_empty() { continue; }
        let host = match &mut backend {
            Some(host) => host,
            None => backend.insert(bridge::Backend::new()?),
        };
        let object = host.compile_typed(&selected, None, arch, "", optimize, false, 0, &Default::default())?;
        let names: Vec<_> = selected.into_iter().map(|b| b.name).collect();
        let leaves = leaf_object::extract(&object, arch, &names)?;
        if leaves.len() != slots.len() { return Err("incomplete leaf object".into()); }
        for (slot, leaf) in slots.into_iter().zip(leaves) {
            results[slot] = leaf;
        }
    }
    Ok(results)
}

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::{MirBinOp as Bin, MirFunc, MirInst, Terminator, ValueId};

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
        for arch in ["x86_64", "aarch64"] {
            for optimize in [false, true] {
                let results = compile_leaves(&bodies, &[0, 1, 2], arch, optimize).unwrap();
                assert_eq!(results.len(), 3);
                for result in results { assert!(!result.unwrap().bytes.is_empty()); }
            }
        }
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
    fn mixed_batch_emits_only_requested_safe_bodies_in_request_order() {
        let bodies = [
            binary(MirTy::I64, Bin::Xor),
            binary(MirTy::I64, Bin::Mul),
            binary(MirTy::F64, Bin::Mul),
        ];
        for arch in ["x86_64", "aarch64"] {
            for optimize in [false, true] {
                let results = compile_leaves(&bodies, &[2, 1, 0, 2], arch, optimize).unwrap();
                assert_eq!(results.len(), 4);
                assert!(results[1].is_err());
                for i in [0, 2, 3] {
                    let leaf = results[i].as_ref().unwrap();
                    assert!(!leaf.bytes.is_empty() && leaf.align.is_power_of_two());
                }
                let bytes = |i: usize| &results[i].as_ref().unwrap().bytes;
                assert_eq!(bytes(0), bytes(3));
                assert_ne!(bytes(0), bytes(2));
            }
        }
    }
}
