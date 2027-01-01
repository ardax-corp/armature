//! Keep runtime object validation in the host. A function that only matches
//! a borrowed enum can operate on its discriminant throughout the private ABI.
use compiler::native_mir::{
    MirCmpOp, MirConst, MirInst, MirTy, NativeBody, Terminator, ValueId,
};

pub(super) fn candidate(body: &NativeBody) -> Option<ValueId> {
    let f = &body.mir;
    let entry = f.blocks.first()?;
    let Terminator::JumpIfMatch { scrutinee, .. } = entry.term.as_ref()? else { return None };
    (f.entry.index() == 0 && f.params.contains(scrutinee)
        && f.types.get(scrutinee.index()) == Some(&MirTy::HeapRef)).then_some(*scrutinee)
}

pub(super) fn prepare(body: &NativeBody, input: ValueId) -> Result<(NativeBody, Vec<ValueId>), String> {
    let f = &body.mir;
    f.verify()?;
    // The host reads the tag immediately after entry checks. Never move it
    // ahead of a failure, a call or a branch that could bypass the match.
    if f.blocks[0].insts.iter().any(|op| {
        !matches!(op, MirInst::Const { .. } | MirInst::Cmp { .. } | MirInst::Cast { .. }
            | MirInst::Select { .. } | MirInst::Unary { .. } | MirInst::Bin { .. })
            || !crate::typed::live_calls::safe_inst(f, op)
    }) {
        return Err("work before enum tag check".into());
    }
    for block in &f.blocks {
        if block.insts.iter().any(|op| op.operands().contains(&input)) {
            return Err("enum parameter used outside a tag test".into());
        }
        match block.term.as_ref().ok_or("missing terminator")? {
            Terminator::JumpIfMatch { scrutinee, payloads, .. }
                if *scrutinee == input && payloads.is_empty() => {}
            Terminator::JumpIfMatch { .. } => return Err("additional enum or payload binding".into()),
            term if term.uses().any(|v| v == input) => return Err("enum reference escapes".into()),
            _ => {}
        }
    }

    let mut projected = body.clone();
    let g = &mut projected.mir;
    g.types[input.index()] = MirTy::I64;
    for block in &mut g.blocks {
        let Some(Terminator::JumpIfMatch { tag, taken, not_taken, .. }) = &block.term else { continue };
        let literal = ValueId(u32::try_from(g.types.len()).map_err(|_| "too many tag values")?);
        let cond = ValueId(literal.0.checked_add(1).ok_or("too many tag values")?);
        g.types.extend([MirTy::I64, MirTy::Bool]);
        block.insts.push(MirInst::Const { dest: literal, c: MirConst::I64(i64::from(*tag)) });
        block.insts.push(MirInst::Cmp {
            dest: cond, ty: MirTy::I64, op: MirCmpOp::Eq, lhs: input, rhs: literal,
        });
        block.term = Some(Terminator::Br { cond, taken: *taken, not_taken: *not_taken });
    }
    let sites = crate::eligible(&projected, crate::Mode::Results)?;
    Ok((projected, sites))
}

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::{BlockId, MirBlock, MirFunc, MirConst, MirCastKind};

    fn classifier() -> NativeBody {
        let mut f = MirFunc::new("classify");
        f.ret_ty = Some(MirTy::I64);
        f.params.push(ValueId(0));
        f.types = vec![MirTy::HeapRef, MirTy::I64, MirTy::I64];
        f.blocks[0].term = Some(Terminator::JumpIfMatch {
            scrutinee: ValueId(0), tag: u32::MAX, payloads: vec![],
            taken: BlockId(1), not_taken: BlockId(2),
        });
        for i in [1, 2] {
            let mut b = MirBlock::new(BlockId(i));
            b.insts.push(MirInst::Const { dest: ValueId(i), c: MirConst::I64(i.into()) });
            b.term = Some(Terminator::Return { lo: Some(ValueId(i)), hi: None, more: vec![] });
            f.blocks.push(b);
        }
        NativeBody { name: f.name.clone(), entry: None, mir: f }
    }

    #[test]
    fn zero_extended_tag_is_an_explicit_host_obligation() {
        let body = classifier();
        let id = candidate(&body).unwrap();
        let (p, sites) = prepare(&body, id).unwrap();
        assert!(sites.is_empty());
        assert_eq!(body.mir.ty(id), MirTy::HeapRef);
        assert_eq!(p.mir.ty(id), MirTy::I64);
        assert!(matches!(p.mir.blocks[0].insts[0], MirInst::Const { c: MirConst::I64(4294967295), .. }));
        let bodies = [body];
        assert!(crate::compile_selected_bodies(&bodies, &[0], "x86_64", true).unwrap()[0].is_err());
        for arch in ["x86_64", "aarch64", "riscv64", "riscv64+v"] {
            let batch = crate::compile_projected_bodies(&bodies, &[0], arch, true).unwrap();
            let selected = batch[0].as_ref().unwrap();
            assert_eq!(selected.enum_tag, Some(id));
            assert!(selected.inputs.is_none());
        }
    }

    #[test]
    fn only_total_scalar_work_can_move_past_the_tag_check() {
        use compiler::native_mir::MirBinOp;
        let mut body = classifier();
        let id = candidate(&body).unwrap();
        let x = ValueId(3);
        body.mir.params.push(x);
        body.mir.types.extend([MirTy::I64, MirTy::I64]);
        for op in [MirBinOp::Xor, MirBinOp::Add, MirBinOp::Div] {
            body.mir.blocks[0].insts = vec![MirInst::Bin {
                dest: ValueId(4), ty: MirTy::I64, op, lhs: x, rhs: x,
            }];
            let result = prepare(&body, id);
            if op == MirBinOp::Xor {
                assert!(result.is_ok());
            } else {
                assert!(matches!(result, Err(s) if s == "work before enum tag check"));
            }
        }
    }

    #[test]
    fn reject_other_uses_and_payload_bindings() {
        let mut body = classifier();
        let id = candidate(&body).unwrap();
        body.mir.blocks[1].insts[0] = MirInst::Cast {
            dest: ValueId(1), kind: MirCastKind::Word, src: id, to: MirTy::I64,
        };
        assert!(prepare(&body, id).is_err());
        let mut body = classifier();
        body.mir.types.push(MirTy::I64);
        if let Some(Terminator::JumpIfMatch { payloads, .. }) = &mut body.mir.blocks[0].term {
            payloads.push(ValueId(3));
        }
        assert!(prepare(&body, id).is_err());
        body.mir.types[0] = MirTy::NicheOpt;
        assert!(candidate(&body).is_none());
    }
}
