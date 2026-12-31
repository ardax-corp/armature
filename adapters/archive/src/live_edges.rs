//! Split an owned read before a potentially trapping scalar call. On both
//! paths the original helper executes exactly once, with its own checked
//! semantics, source locations and reporter. Only the failure path releases
//! the row first, so even a non-returning reporter observes balanced owners.
use super::{live_calls, live_guard, scalar, Calls, Inst, MirFunc, OwnedRead, ReadIndex, ValueId,
            BRANCH, CALL, CONST, OWNER, TRAP};
use std::collections::{BTreeSet, HashMap};

pub(super) struct Split {
    pub dest: ValueId,
    carry: Vec<ValueId>,
}

// Plan in reverse so each successful edge carries only the scalars used
// by this call, subsequent calls or the terminal index. Pop in MIR order.
pub(super) fn plan(f: &MirFunc, read: &OwnedRead, calls: &mut Calls) -> Result<(Vec<Split>, BTreeSet<ValueId>), String> {
    let mut splits = Vec::new();
    let mut needed = BTreeSet::new();
    if let Some(ReadIndex::Value(v)) = read.at { needed.insert(v); }
    for op in f.block(read.block).insts[read.calls.clone()].iter().rev() {
        let Inst::Call { dest, target, args, .. } = op else {
            return Err("expected a scalar call before the owned read".into());
        };
        let callee = calls.labels.get(&target.0).ok_or("missing call target")?;
        let body = calls.bodies.get(callee.index as usize).ok_or("missing scalar helper")?;
        let params = &body.mir.params;
        if callee.result != f.ty(*dest) || params.len() != args.len()
            || args.iter().zip(params).any(|(&v, &p)| f.ty(v) != body.mir.ty(p))
        {
            return Err("owned read helper signature mismatch".into());
        }
        needed.remove(dest);
        needed.extend(args.iter().copied());
        let guard = match calls.leaves.entry(target.0) {
            std::collections::hash_map::Entry::Occupied(entry) => entry.into_mut(),
            std::collections::hash_map::Entry::Vacant(entry) => {
                let check = if live_calls::safe(&body.mir) { None } else {
                    live_guard::analyze(target.0, calls.bodies, &calls.labels)?
                };
                entry.insert(check)
            }
        };
        if guard.is_some() {
            if needed.len() >= 256 || args.len() >= 256 {
                return Err("checked helper exceeds live owner argument limit".into());
            }
            splits.push(Split { dest: *dest, carry: needed.iter().copied().collect() });
        }
    }
    Ok((splits, needed))
}

impl Split {
    pub(super) fn emit(self, f: &MirFunc, out: &mut Vec<i64>, block: i64,
        ids: &mut HashMap<ValueId, i64>, owner: i64, args: &[ValueId], callee: i64,
        release: i64, next: &mut i64, guard: &live_guard::Guard,
    ) -> Result<(i64, [i64; 3]), String> {
        let id = |v: &ValueId| ids.get(v).copied().ok_or("missing guarded helper input");
        let mut inputs = Vec::with_capacity(args.len() + guard.scratch());
        for v in args { inputs.push(id(v)?); }
        let failed = guard.emit(out, next, &mut inputs);
        let fail_n = 1 + inputs.len() as i64;
        let pass_n = 1 + self.carry.len() as i64;
        out.extend([BRANCH, failed, block + 1, fail_n, owner]);
        out.extend(inputs);
        out.extend([block + 2, pass_n, owner]);
        for v in &self.carry { out.push(id(v)?); }

        out.extend([fail_n, OWNER]);
        for &v in args { out.push(scalar(f.ty(v))?); }
        out.push(4);
        let drop = out.len() as i64;
        out.extend([CALL, release, 1, 0]);
        let call = out.len() as i64;
        out.extend([CALL, callee, fail_n - 1]);
        out.extend(1..fail_n);
        // The checked helper traps. Terminate its syntactic continuation
        // defensively instead of rejoining a path with a consumed owner.
        out.extend([CONST, 3, 1, CONST, 3, guard.site]);
        let trap = out.len() as i64;
        out.extend([TRAP, fail_n + 2, fail_n + 3]);

        out.extend([pass_n, OWNER]);
        ids.clear();
        for (pos, v) in self.carry.into_iter().enumerate() {
            out.push(scalar(f.ty(v))?);
            ids.insert(v, pos as i64 + 1);
        }
        Ok((pass_n, [drop, call, trap]))
    }
}

// The original owner survives the borrowed call on both edges. Only the
// success edge receives a second owner, even when both tokens are equal.
pub(super) fn share(f: &MirFunc, out: &mut Vec<i64>, block: i64,
    ids: &mut HashMap<ValueId, i64>, carry: &BTreeSet<ValueId>, original: i64,
    result: i64, release: i64, reporter: i64, site: ValueId,
) -> Result<(i64, [i64; 3]), String> {
    let params = 2 + carry.len() as i64;
    if params > 256 { return Err("row share exceeds live owner argument limit".into()); }
    out.extend([super::CHECK_OWNER, block + 2, params, result, original]);
    for v in carry { out.push(*ids.get(v).ok_or("missing row share continuation input")?); }
    out.extend([block + 1, 1, original]);

    out.extend([1, OWNER, 3 + i64::from(reporter >= 0)]);
    let drop = out.len() as i64;
    out.extend([CALL, release, 1, 0, CONST, 3, 0, CONST, 3, i64::from(site.0)]);
    let mut report = 0;
    if reporter >= 0 {
        report = out.len() as i64;
        out.extend([CALL, reporter, 2, 2, 3]);
    }
    let trap = out.len() as i64;
    out.extend([TRAP, 2, 3]);

    out.extend([params, OWNER, OWNER]);
    ids.clear();
    for (pos, &v) in carry.iter().enumerate() {
        out.push(scalar(f.ty(v))?);
        ids.insert(v, pos as i64 + 2);
    }
    Ok((params, [drop, report, trap]))
}
