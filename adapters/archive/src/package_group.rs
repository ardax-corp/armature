//! A closed group can move as one unit. Its calls bind to other entries in
//! the same byte buffer, with no dependence on a loader or runtime imports.
use super::{Mode, NativeBody, bridge, eligible, leaf_object, on_worker, typed};
use std::collections::HashSet;

/// Position-independent Linux machine code. Copy the entire buffer to a
/// base aligned to `align`; entry `i` starts at base + `offsets[i]`.
#[derive(Debug)]
pub struct PackageGroup {
    pub bytes: Vec<u8>,
    pub align: u64,
    /// In request order, independent of call order and original labels.
    pub offsets: Vec<usize>,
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

fn compile_group(
    bodies: &[NativeBody], indices: &[usize], arch: &str, optimize: bool, mode: Mode,
) -> Result<PackageGroup, String> {
    leaf_object::target(arch)?;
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
        let group = typed::Group::encode_closed(&selected, arch, optimize)?;
        let (bytes, offsets) = bridge::Backend::new()?.compile_text(group, selected.len(), arch, optimize)?;
        Ok(PackageGroup { bytes, offsets, align: 16 })
    })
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
    fn groups_bind_selected_indices_in_order_and_allow_repeated_edges() {
        for ty in [Ty::I64, Ty::F64, Ty::Bool] {
            let mut root = make(11, ty, &[22, 33, 22]);
            root.entry = None;
            let bodies = [
                root, make(22, ty, &[44]), make(33, ty, &[44]), make(44, ty, &[]),
                make(55, ty, &[55]), // outside the selection
            ];
            for arch in leaf_object::TARGETS.map(|target| target.arch) {
                for optimize in [false, true] {
                    let group = compile_package_group(&bodies, &[1, 3, 0, 2], arch, optimize).unwrap();
                    assert_eq!(group.align, 16);
                    assert_eq!(group.offsets.len(), 4);
                    assert_eq!(group.offsets[0], 0);
                    assert!(group.offsets.windows(2).all(|w| w[0] < w[1]));
                    assert!(group.offsets.iter().all(|&o| o % 16 == 0 && o < group.bytes.len()));
                }
            }
        }
    }

    #[test]
    fn rejects_unresolved_recursive_and_mismatched_calls_before_codegen() {
        let reject = |bodies: &[NativeBody], ids: &[usize], reason: &str| {
            for compile in [compile_package_group, compile_package_result_group] {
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
        reject(&[trap], &[0], "scalar package leaf");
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
