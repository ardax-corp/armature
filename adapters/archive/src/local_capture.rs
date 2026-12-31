//! A nonentry allocation may execute again on a backedge. Reusing its
//! stack slot is safe only when no reference survives the defining block.
//! The callback planner checks forwarded calls and dispatcher signatures.
//! The named-function planner checks the complete counted cleanup sequence.
use compiler::native_mir::{MirAllocKind, MirCastKind as Cast, MirFunc, MirInst as Inst, MirTy as Ty};
use std::collections::HashMap;

pub(super) fn check(f: &MirFunc) -> Result<(), String> {
    let bad = |v| format!("{}: stack capture {v} must be used locally in its allocation block", f.name);
    // Collect before checking uses: phi sources can name later blocks.
    let mut roots = HashMap::new();
    for block in &f.blocks {
        if block.id == f.entry { continue; }
        for (index, inst) in block.insts.iter().enumerate() {
            if let Inst::Alloc { dest, kind: MirAllocKind::Fn { .. }, elems, .. } = inst
                && !elems.is_empty()
            {
                if roots.insert(*dest, (block.id, index)).is_some() {
                    return Err(bad(*dest));
                }
            }
        }
    }
    if roots.is_empty() { return Ok(()); }

    let counted = !f.homes.is_empty() && f.cleanup.is_some();
    for block in &f.blocks {
        for (index, inst) in block.insts.iter().enumerate() {
            for v in inst.operands() {
                let Some(&(owner, start)) = roots.get(&v) else { continue };
                if owner != block.id || index <= start { return Err(bad(v)); }
                match inst {
                    Inst::Call { .. } | Inst::ClearWord { .. } => {}
                    // The environment may be invoked but cannot be passed
                    // as a separate argument to the indirect call.
                    Inst::CallIndirect { callee, args, .. }
                        if *callee == v && !args.contains(&v) => {}
                    Inst::RcInc { guard: None, .. } | Inst::RcDec { guard: None, .. }
                        if counted => {}
                    // Only the word saved immediately after this allocation
                    // is private root bookkeeping. named::cleanup verifies
                    // that the bits have no other uses, including on unwind.
                    Inst::Cast { dest, kind: Cast::Word, to: Ty::I64, .. }
                        if counted && index == start + 2
                            && matches!(block.insts[index - 1], Inst::RcInc { src, guard: None, .. } if src == v)
                            && matches!(block.insts.get(index + 1), Some(Inst::HomeStore { value, .. }) if value == dest) => {}
                    _ => return Err(bad(v)),
                }
            }
        }
        if let Some(term) = &block.term
            && let Some(v) = term.uses().find(|v| roots.contains_key(v))
        {
            return Err(bad(v));
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::{BlockId, Label, MirBlock, Terminator, ValueId};

    const INPUT: ValueId = ValueId(0);
    const ROOT: ValueId = ValueId(1);

    fn call(dest: u32) -> Inst {
        Inst::Call {
            dest: ValueId(dest), target: Label(42), args: vec![ROOT, INPUT],
            dest_hi: None, dest_more: vec![],
        }
    }

    fn repeated() -> MirFunc {
        let mut f = MirFunc::new("repeated");
        f.params = vec![INPUT];
        f.types = vec![Ty::I64, Ty::HeapRef, Ty::I64, Ty::I64];
        f.blocks[0].term = Some(Terminator::Jump { dest: BlockId(1) });
        let mut b = MirBlock::new(BlockId(1));
        b.insts = vec![
            Inst::Alloc { dest: ROOT, kind: MirAllocKind::Fn {
                target: Label(7), operand: 65537, mask: 0,
            }, elems: vec![INPUT], kinds: 1 },
            call(2),
            call(3),
        ];
        b.term = Some(Terminator::Jump { dest: b.id });
        f.blocks.push(b);
        f
    }

    #[test]
    fn repeat_in_place_but_never_carry_or_alias() {
        let mut f = repeated();
        check(&f).unwrap();
        f.blocks[1].insts.swap(0, 1);
        assert!(check(&f).is_err());
        f.blocks[1].insts.swap(0, 1);
        f.blocks[0].insts.push(call(4));
        assert!(check(&f).is_err());
        f.blocks[0].insts[0] = Inst::Phi {
            dest: ValueId(4), ty: Ty::HeapRef, args: vec![(BlockId(1), ROOT)],
        };
        assert!(check(&f).is_err());
        f.blocks[0].insts.clear();
        for inst in [
            Inst::Select { dest: ValueId(4), cond: INPUT, then: ROOT, els: ROOT, ty: Ty::HeapRef },
            Inst::Cast { dest: ValueId(4), kind: Cast::Word, src: ROOT, to: Ty::I64 },
            Inst::RcInc { dest: ValueId(4), src: INPUT, guard: Some(ROOT) },
            Inst::HomeStore { dest: ValueId(4), home: 0, value: ROOT },
        ] {
            f.blocks[1].insts.push(inst);
            assert!(check(&f).is_err());
            f.blocks[1].insts.pop();
        }
    }

    #[test]
    fn allow_only_the_counted_home_cast() {
        let mut f = repeated();
        f.homes.push(Ty::I64);
        f.cleanup = Some(Box::new(MirFunc::new("pad")));
        let bits = Inst::Cast { dest: ValueId(5), kind: Cast::Word, src: ROOT, to: Ty::I64 };
        f.blocks[1].insts.splice(1..1, [
            Inst::RcInc { dest: ValueId(4), src: ROOT, guard: None },
            bits,
            Inst::HomeStore { dest: ValueId(6), home: 0, value: ValueId(5) },
        ]);
        // The named planner separately proves balanced cleanup and pad contents.
        check(&f).unwrap();
        f.blocks[1].insts.push(Inst::Cast {
            dest: ValueId(7), kind: Cast::Word, src: ROOT, to: Ty::I64,
        });
        assert!(check(&f).is_err());
        f.blocks[1].insts.pop();
        f.blocks[1].insts.remove(3);
        assert!(check(&f).is_err());
    }

    #[test]
    fn dispatcher_cannot_receive_an_alias() {
        let mut f = repeated();
        f.blocks[1].insts[1] = Inst::CallIndirect {
            dest: ValueId(2), callee: ROOT, args: vec![INPUT], pair: None, dicts: 0,
        };
        check(&f).unwrap();
        if let Inst::CallIndirect { args, .. } = &mut f.blocks[1].insts[1] {
            args.push(ROOT);
        }
        assert!(check(&f).is_err());
    }

    #[test]
    fn no_terminator_uses_even_in_the_defining_block() {
        let mut f = repeated();
        for term in [
            Terminator::Return { lo: Some(INPUT), hi: Some(INPUT), more: vec![ROOT] },
            Terminator::Br { cond: ROOT, taken: BlockId(0), not_taken: BlockId(1) },
        ] {
            f.blocks[1].term = Some(term);
            assert!(check(&f).is_err());
        }
    }

    #[test]
    fn leave_entry_captures_and_named_tokens_to_the_callback_planner() {
        let mut f = repeated();
        f.blocks[0].insts.push(call(4));
        if let Inst::Alloc { elems, .. } = &mut f.blocks[1].insts[0] {
            elems.clear();
        }
        check(&f).unwrap();
        let mut f = repeated();
        let alloc = f.blocks[1].insts.remove(0);
        f.blocks[0].insts.push(alloc);
        check(&f).unwrap();
    }
}
