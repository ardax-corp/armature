//! Order direct helpers for bottom-up guard construction. MIR verification
//! covers local operands. Cross-body signatures must agree at every call.
use super::live_calls::scalar;
use super::{Callee, Inst, MirFunc, NativeBody};
use std::collections::HashMap;

pub(super) fn order(
    root: u32, bodies: &[NativeBody], labels: &HashMap<u32, Callee>,
) -> Result<Vec<u32>, String> {
    let lookup = |label: u32| {
        let callee = labels.get(&label).ok_or_else(|| format!("missing call target {label}"))?;
        let body = bodies.get(callee.index as usize)
            .ok_or_else(|| format!("missing scalar helper {label}"))?;
        Ok::<_, String>((callee, &body.mir))
    };
    // Keep one resumable instruction cursor per active function instead of
    // copying adjacency lists or recursing on the host call stack.
    fn frame(label: u32, f: &MirFunc) -> (u32, &MirFunc, impl Iterator<Item = &Inst>) {
        (label, f, f.blocks.iter().flat_map(|b| &b.insts))
    }
    let mut first = frame(root, lookup(root)?.1);
    // Common leaf case needs neither a traversal stack nor a visit map.
    let Some(call) = first.2.find(|inst| matches!(inst, Inst::Call { .. })) else {
        return Ok(vec![root]);
    };
    let mut pending = Some(call);
    let mut stack = vec![first];
    let mut finished = HashMap::from([(root, false)]);
    let mut result = Vec::new();
    while let Some((label, caller, cursor)) = stack.last_mut() {
        let Some(inst) = pending.take().or_else(|| cursor.next()) else {
            result.push(*label);
            finished.insert(*label, true);
            stack.pop();
            continue;
        };
        let Inst::Call { dest, dest_hi, dest_more, target, args } = inst else { continue };
        let (callee, f) = lookup(target.0)?;
        if dest_hi.is_some() || !dest_more.is_empty() || callee.high.is_some() || callee.option_tag
            || !scalar(callee.result) || caller.ty(*dest) != callee.result
            || f.ret_ty != Some(callee.result) || f.ret_hi_ty.is_some() || !f.ret_more_tys.is_empty()
            || args.len() != f.params.len()
            || args.iter().zip(&f.params).any(|(&arg, &param)| {
                let ty = caller.ty(arg);
                !scalar(ty) || ty != f.ty(param)
            })
        {
            return Err(format!("{}: nested helper signature mismatch at {dest}", caller.name));
        }
        match finished.get(&target.0) {
            Some(true) => continue,
            Some(false) => return Err(format!("{}: recursive live owner helper", f.name)),
            None => {
                finished.insert(target.0, false);
                stack.push(frame(target.0, f));
            }
        }
    }
    Ok(result)
}

#[cfg(test)]
mod tests {
    use super::*;
    use super::super::{Bin, live_calls, live_guard};
    use compiler::native_mir::{Label, MirTy as Ty, Terminator, ValueId};

    fn helper(label: u32, calls: &[u32]) -> NativeBody {
        let mut f = MirFunc::new("helper");
        f.params = vec![ValueId(0), ValueId(1)];
        f.types = vec![Ty::I64, Ty::Bool];
        f.ret_ty = Some(Ty::I64);
        let mut result = ValueId(0);
        for &target in calls {
            result = ValueId(f.types.len() as u32);
            f.types.push(Ty::I64);
            f.blocks[0].insts.push(Inst::Call {
                dest: result, dest_hi: None, dest_more: vec![], target: Label(target),
                args: f.params.clone(),
            });
        }
        f.blocks[0].term = Some(Terminator::Return { lo: Some(result), hi: None, more: vec![] });
        NativeBody { name: f.name.clone(), entry: Some(Label(label)), mir: f }
    }

    fn labels(bodies: &[NativeBody]) -> HashMap<u32, Callee> {
        bodies.iter().enumerate().map(|(i, b)| (b.entry.unwrap().0, Callee {
            index: i as i64, result: b.mir.ret_ty.unwrap(), high: b.mir.ret_hi_ty, option_tag: false,
        })).collect()
    }

    #[test]
    fn diamond_emits_each_reachable_helper_once_before_its_callers() {
        let bodies = [
            helper(38, &[4]), helper(4, &[]), helper(1, &[38, 6, 38]),
            helper(6, &[4]), helper(5, &[5]),
        ];
        for b in &bodies { b.mir.verify().unwrap(); }
        assert_eq!(order(1, &bodies, &labels(&bodies)).unwrap(), [4, 38, 6, 1]);
        assert_eq!(order(4, &bodies, &labels(&bodies)).unwrap(), [4]);
    }

    #[test]
    fn deep_chain_needs_no_host_recursion() {
        let mut bodies: Vec<_> = (0..4096).map(|i| helper(i, &[i + 1])).collect();
        bodies.push(helper(4096, &[]));
        let postorder = order(0, &bodies, &labels(&bodies)).unwrap();
        assert!(postorder.into_iter().eq((0..=4096).rev()));
    }

    #[test]
    fn repeated_total_calls_do_not_expand_the_guard_plan() {
        // Twenty bodies describe over half a million calls. Never execute
        // this tree or duplicate the leaf arithmetic in the caller.
        let mut bodies: Vec<_> = (0..19).map(|i| helper(i, &[i + 1, i + 1])).collect();
        let mut leaf = helper(19, &[]);
        leaf.mir.types.push(Ty::I64);
        leaf.mir.blocks[0].insts.push(Inst::Bin {
            dest: ValueId(2), ty: Ty::I64, op: Bin::Xor,
            lhs: ValueId(0), rhs: ValueId(0),
        });
        leaf.mir.blocks[0].term = Some(Terminator::Return {
            lo: Some(ValueId(2)), hi: None, more: vec![],
        });
        bodies.push(leaf);
        for b in &bodies { b.mir.verify().unwrap(); }
        let labels = labels(&bodies);
        assert!(live_guard::analyze(0, &bodies, &labels).unwrap().is_none());

        // Changing just the leaf to a checked operation must restore the
        // usual expansion limit instead of skipping the overflow check.
        let Inst::Bin { op, .. } = &mut bodies[19].mir.blocks[0].insts[0] else { unreachable!() };
        *op = Bin::Add;
        let error = live_guard::analyze(0, &bodies, &labels).err().unwrap();
        assert!(error.contains("65536 copied steps"), "{error}");
    }

    #[test]
    fn nested_float_calls_require_every_reachable_body_to_be_total() {
        let mut bodies = [helper(1, &[2, 2]), helper(2, &[3]), helper(3, &[])];
        for b in &mut bodies {
            let f = &mut b.mir;
            f.types.fill(Ty::F64);
            f.ret_ty = Some(Ty::F64);
            f.verify().unwrap();
        }
        let labels = labels(&bodies);
        assert!(!live_calls::safe(&bodies[0].mir));
        assert!(live_guard::analyze(1, &bodies, &labels).unwrap().is_none());

        // A libm call in the deepest helper must defeat the proof even
        // when both callers only pass through the returned scalar.
        let f = &mut bodies[2].mir;
        f.types.push(Ty::F64);
        f.blocks[0].insts.push(Inst::Bin {
            dest: ValueId(2), op: Bin::Rem, ty: Ty::F64,
            lhs: ValueId(0), rhs: ValueId(1),
        });
        f.blocks[0].term = Some(Terminator::Return {
            lo: Some(ValueId(2)), hi: None, more: vec![],
        });
        f.verify().unwrap();
        assert!(live_guard::analyze(1, &bodies, &labels).is_err());
    }

    #[test]
    fn rejects_recursion_and_missing_labels() {
        let bodies = [helper(1, &[1]), helper(2, &[3]), helper(3, &[2]), helper(4, &[5])];
        let mut labels = labels(&bodies);
        for root in 1..=5 { assert!(order(root, &bodies, &labels).is_err()); }
        labels.get_mut(&1).unwrap().index = -1;
        assert!(order(1, &bodies, &labels).is_err());
    }

    #[test]
    fn repeated_bool_results_must_match_each_destination_and_the_declared_body() {
        let mut bodies = [helper(1, &[2, 2, 3]), helper(2, &[]), helper(3, &[])];
        let caller = &mut bodies[0].mir;
        caller.types[2..4].fill(Ty::Bool);
        // Pass the first result back into the same helper. Keep the second
        // unused so a wrong destination type cannot fail a later argument check.
        let Inst::Call { args, .. } = &mut caller.blocks[0].insts[1] else { unreachable!() };
        args[1] = ValueId(2);
        bodies[1].mir.ret_ty = Some(Ty::Bool);
        bodies[1].mir.blocks[0].term = Some(Terminator::Return {
            lo: Some(ValueId(1)), hi: None, more: vec![],
        });
        for b in &bodies { b.mir.verify().unwrap(); }
        let mut labels = labels(&bodies);
        assert_eq!(order(1, &bodies, &labels).unwrap(), [2, 3, 1]);

        bodies[0].mir.types[3] = Ty::I64;
        assert!(order(1, &bodies, &labels).is_err());
        bodies[0].mir.types[3] = Ty::Bool;
        bodies[1].mir.ret_ty = Some(Ty::I64);
        assert!(order(1, &bodies, &labels).is_err());
        bodies[1].mir.ret_ty = Some(Ty::Bool);
        labels.get_mut(&2).unwrap().result = Ty::I64;
        assert!(order(1, &bodies, &labels).is_err());
        labels.get_mut(&2).unwrap().result = Ty::Bool;
        for target in [2, 3] {
            labels.get_mut(&target).unwrap().option_tag = true;
            assert!(order(1, &bodies, &labels).is_err());
            labels.get_mut(&target).unwrap().option_tag = false;
        }
    }

    #[test]
    fn validates_every_call_even_to_an_already_visited_helper() {
        let check = |mutate: fn(&mut [NativeBody; 2])| {
            let mut bodies = [helper(1, &[2, 2]), helper(2, &[])];
            mutate(&mut bodies);
            assert!(order(1, &bodies, &labels(&bodies)).is_err());
        };
        check(|b| if let Inst::Call { args, .. } = &mut b[0].mir.blocks[0].insts[1] {
            args.swap(0, 1);
        });
        check(|b| if let Inst::Call { args, .. } = &mut b[0].mir.blocks[0].insts[1] {
            args.pop();
        });
        check(|b| if let Inst::Call { dest_hi, .. } = &mut b[0].mir.blocks[0].insts[1] {
            *dest_hi = Some(ValueId(0));
        });
        check(|b| if let Inst::Call { dest_more, .. } = &mut b[0].mir.blocks[0].insts[1] {
            dest_more.push(ValueId(0));
        });
        check(|b| b[0].mir.types[3] = Ty::Bool);
        check(|b| b[1].mir.ret_ty = Some(Ty::Bool));
        check(|b| {
            b[0].mir.types[2] = Ty::F64;
            b[1].mir.ret_ty = Some(Ty::F64);
        });
        check(|b| b[1].mir.ret_hi_ty = Some(Ty::I64));
        check(|b| b[1].mir.ret_more_tys.push(Ty::I64));
        check(|b| b[1].mir.types[1] = Ty::F64);
        check(|b| for body in b { body.mir.types[1] = Ty::HeapRef; });
    }
}
