//! Recognize pure integer equality ladders after Coil's MIR passes.
//! All branch destinations and phi predecessors refer to original MIR.
use super::{BlockId, Cmp, Inst, MirConst, MirFunc, PhiIndex, Terminator, Ty, ValueId, edge_inputs};
use std::collections::{BTreeSet, HashMap, HashSet};

// Seven sparse tests take at most four comparisons in the balanced
// tree. Shorter ladders can be cheaper as a sequence of direct branches.
pub(super) const MIN_CASES: usize = 7;

pub(super) struct Switch {
    pub selector: ValueId,
    pub cases: Vec<(i64, BlockId, BlockId)>, // key, predecessor, hit
    pub fallback: (BlockId, BlockId),
}

struct Test {
    selector: ValueId,
    literal: ValueId,
    condition: ValueId,
    key: i64,
    hit: BlockId,
    miss: BlockId,
}

fn test(f: &MirFunc, at: BlockId) -> Option<Test> {
    let b = f.block(at);
    let Terminator::Br { cond, taken, not_taken } = b.term.as_ref()? else { return None };
    let [.., Inst::Const { dest: literal, c: MirConst::I64(key) },
        Inst::Cmp { dest, ty: Ty::I64, op, lhs, rhs }] = b.insts.as_slice()
    else { return None };
    if cond != dest || taken == not_taken || f.ty(*literal) != Ty::I64 || f.ty(*cond) != Ty::Bool {
        return None;
    }
    let selector = if rhs == literal { *lhs } else if lhs == literal { *rhs } else { return None };
    if selector == *literal || f.ty(selector) != Ty::I64 { return None; }
    let (hit, miss) = match op {
        Cmp::Eq => (*taken, *not_taken),
        Cmp::Ne => (*not_taken, *taken),
        _ => return None,
    };
    Some(Test { selector, literal: *literal, condition: *cond, key: *key, hit, miss })
}

// Only the head can have a prefix. A forward, single-entry miss edge
// ensures no external predecessor needs a removed block.
fn interior(f: &MirFunc, preds: &[Vec<BlockId>], from: BlockId, to: BlockId) -> bool {
    from.index() < to.index() && preds[to.index()].as_slice() == [from]
        && f.block(to).insts.len() == 2
}

pub(super) fn plan(
    f: &MirFunc, candidates: &[BlockId], preds: &[Vec<BlockId>],
    live: &[BTreeSet<ValueId>], reordered: &PhiIndex, defs: &[Option<BlockId>], starts: &mut [i64],
) -> Result<HashMap<BlockId, Switch>, String> {
    let mut plans = HashMap::new();
    if candidates.len() < MIN_CASES { return Ok(plans); }
    let mut skipped = 0;
    let mut inputs = HashSet::new();
    let mut cases = Vec::new();
    for &head in candidates {
        if starts[head.index()] < 0 { continue; }
        let Some(first) = test(f, head) else { continue };
        // Visit even an unprofitable or ineligible chain only once.
        if let &[p] = preds[head.index()].as_slice()
            && interior(f, preds, p, head)
            && test(f, p).is_some_and(|t| t.miss == head && t.selector == first.selector)
        {
            continue;
        }
        let selector = first.selector;
        let removed = [first.literal, first.condition];
        let mut at = head;
        let mut current = first;
        cases.clear();
        let fallback = loop {
            cases.push((current.key, at, current.hit));
            let next = current.miss;
            if interior(f, preds, at, next)
                && let Some(step) = test(f, next)
                && step.selector == selector
            {
                at = next;
                current = step;
            } else {
                break (at, next);
            }
        };
        if cases.len() < MIN_CASES { continue; }
        cases.sort_unstable_by_key(|arm| arm.0);
        if cases.windows(2).any(|pair| pair[0].0 == pair[1].0) { continue; }
        // Every outgoing argument must already exist before the first
        // comparison. This also catches escaping constants and conditions,
        // including phi inputs that do not appear in the target live-ins.
        inputs.clear();
        inputs.insert(selector);
        let mut valid = true;
        for (from, to) in cases.iter().map(|&(_, p, t)| (p, t)).chain([fallback]) {
            edge_inputs(f, live, reordered, from, to, |v| {
                if removed.contains(&v)
                    || (defs[v.index()] != Some(head) && !live[head.index()].contains(&v))
                    || (inputs.insert(v) && inputs.len() > 256)
                {
                    valid = false;
                }
                Ok(())
            })?;
            if !valid { break; }
        }
        if !valid { continue; }
        for &(_, from, _) in &cases {
            if from != head {
                starts[from.index()] = -1;
                skipped += 1;
            }
        }
        plans.insert(head, Switch { selector, cases: std::mem::take(&mut cases), fallback });
    }
    if !plans.is_empty() {
        // Keep the existing split-block numbering, subtracting exactly
        // one for each removed two-instruction block. Equal offsets
        // mark empty ranges, even next to select continuations.
        for i in (0..starts.len()).rev() {
            if starts[i] < 0 {
                starts[i] = starts[i + 1];
                skipped -= 1;
            } else {
                starts[i] -= skipped;
            }
        }
    }
    Ok(plans)
}

#[cfg(test)]
mod tests {
    use super::*;
    use super::super::{Group, Imports, NativeBody, FEATURE_SWITCH, SWITCH, RETURN};

    // Distinct predecessor arguments to one join. Alternate Eq and Ne,
    // commute the constant and sort keys opposite to block numbering.
    fn ladder(count: u32) -> NativeBody {
        let mut f = MirFunc::new("pick");
        f.ret_ty = Some(Ty::I64);
        f.params = vec![ValueId(0), ValueId(1), ValueId(2)];
        f.types = vec![Ty::I64; 3];
        let join = BlockId(count);
        let fallback = BlockId(count + 1);
        for id in 1..=count + 1 {
            let mut b = f.blocks[0].clone();
            b.id = BlockId(id);
            f.blocks.push(b);
        }
        let mut args = Vec::new();
        for i in 0..count {
            let key = ValueId(f.types.len() as u32);
            let cond = ValueId(key.0 + 1);
            f.types.extend([Ty::I64, Ty::Bool]);
            let b = &mut f.blocks[i as usize];
            b.insts.push(Inst::Const { dest: key, c: MirConst::I64((count - i) as i64) });
            let next = if i + 1 == count { fallback } else { BlockId(i + 1) };
            let (op, lhs, rhs, taken, not_taken) = if i % 2 == 0 {
                (Cmp::Eq, ValueId(0), key, join, next)
            } else {
                (Cmp::Ne, key, ValueId(0), next, join)
            };
            b.insts.push(Inst::Cmp { dest: cond, ty: Ty::I64, op, lhs, rhs });
            b.term = Some(Terminator::Br { cond, taken, not_taken });
            args.push((b.id, ValueId(1 + i % 2)));
        }
        let dest = ValueId(f.types.len() as u32);
        f.types.push(Ty::I64);
        f.blocks[join.index()].insts.push(Inst::Phi { dest, ty: Ty::I64, args });
        f.blocks[join.index()].term = Some(Terminator::Return { lo: Some(dest), hi: None, more: vec![] });
        f.blocks[fallback.index()].term = Some(Terminator::Return { lo: Some(ValueId(0)), hi: None, more: vec![] });
        NativeBody { name: "pick".into(), entry: None, mir: f }
    }

    fn encode(body: &NativeBody, balance_switches: bool) -> Group {
        let options = Imports { balance_switches, ..Default::default() };
        Group::encode(std::slice::from_ref(body), true, false, &options, "x86_64", true).unwrap()
    }

    #[test]
    fn folds_only_when_requested_and_forwards_original_phi_inputs() {
        let body = ladder(7);
        let options = Imports { balance_switches: true, ..Default::default() };
        assert!(Group::encode(std::slice::from_ref(&body), true, false, &options, "x86_64", false).is_err());
        let old = encode(&body, false);
        assert_eq!(old.words[2], 11);
        let new = encode(&body, true);
        assert_eq!(new.words[2], 21);
        assert_ne!(new.words[3] & FEATURE_SWITCH, 0);
        let mut expected = vec![3, 0, SWITCH, 0, 7, 2, 1, 0];
        for key in 1..=7 {
            expected.extend([key, 1, 1, 1 + (7 - key) % 2]);
        }
        expected.extend([1, 3, 0, RETURN, 0, 1, 3, 0, RETURN, 0]);
        assert_eq!(&new.words[12..], expected);
        assert!(new.words.len() < old.words.len());
    }

    fn unchanged(body: &NativeBody) {
        assert_eq!(encode(body, true).words, encode(body, false).words);
    }

    #[test]
    fn preserves_short_repeated_and_escaping_tests() {
        unchanged(&ladder(6));
        let mut duplicate = ladder(7);
        duplicate.mir.blocks[0].insts[0] = Inst::Const { dest: ValueId(3), c: MirConst::I64(1) };
        unchanged(&duplicate);
        for pred in [0, 3, 6] {
            let mut escaping = ladder(7);
            if let Inst::Phi { args, .. } = &mut escaping.mir.blocks[7].insts[0] {
                args[pred].1 = ValueId(3 + 2 * pred as u32);
            }
            unchanged(&escaping);
        }
        let mut changed = ladder(7);
        if let Inst::Cmp { lhs, .. } = &mut changed.mir.blocks[2].insts[1] {
            *lhs = ValueId(1);
        }
        unchanged(&changed);
    }

    #[test]
    fn scalar_select_precedes_switch_without_splitting_the_head() {
        let mut body = ladder(7);
        let f = &mut body.mir;
        let flag = ValueId(f.types.len() as u32);
        let choice = ValueId(flag.0 + 1);
        f.types.extend([Ty::Bool, Ty::I64]);
        f.params.push(flag);
        f.blocks[0].insts.insert(0, Inst::Select {
            cond: flag, dest: choice, ty: Ty::I64, then: ValueId(1), els: ValueId(2),
        });
        if let Inst::Phi { args, .. } = &mut f.blocks[7].insts[0] {
            args[0].1 = choice;
        }
        let encoded = encode(&body, true);
        assert_eq!(encoded.words[2], 26);
        assert_eq!(&encoded.words[13..21], &[3, 1, super::super::SELECT, 3, 1, 2, SWITCH, 0]);
        assert_eq!(&encoded.words[21..25], &[7, 2, 1, 0]);
        let mut managed = Imports { balance_switches: true, ..Default::default() };
        managed.hook("--release", "release").unwrap();
        let original = Group::encode(&[body], false, false, &managed, "aarch64", true).unwrap();
        assert_eq!(original.words[3] & FEATURE_SWITCH, 0);
    }

    #[test]
    fn preserves_nonexclusive_ladders_and_interior_operations() {
        let mut extra = ladder(7);
        let new_id = ValueId(extra.mir.types.len() as u32);
        extra.mir.types.push(Ty::I64);
        extra.mir.blocks[3].insts.insert(0, Inst::Const { dest: new_id, c: MirConst::I64(19) });
        unchanged(&extra);

        let mut shared = ladder(7);
        // Fallback enters the fourth comparison through a backedge.
        // Removing the fourth block would break this predecessor.
        shared.mir.blocks[8].term = Some(Terminator::Jump { dest: BlockId(3) });
        unchanged(&shared);
    }

    #[test]
    fn refuses_too_many_input_values_for_one_dispatch() {
        let mut body = ladder(7);
        let f = &mut body.mir;
        // The first branch alone uses 255 different source constants.
        // Combined with the selector and the original phi arguments the
        // new dispatch could exceed the generated block parameter limit.
        for _ in 0..255 {
            let literal = ValueId(f.types.len() as u32);
            let dest = ValueId(literal.0 + 1);
            f.types.extend([Ty::I64, Ty::I64]);
            f.blocks[0].insts.insert(0, Inst::Const { dest: literal, c: MirConst::I64(10) });
            let args = (0..7).map(|i| (BlockId(i), if i == 0 { literal } else { ValueId(1) })).collect();
            f.blocks[7].insts.push(Inst::Phi { dest, ty: Ty::I64, args });
        }
        unchanged(&body);
    }
}
