//! Project compiler-generated module setup into archive startup operations
//! when every C declaration is explicitly bound by the embedding program.
use common::{StartupOp, WORD_SCALAR, WORD_UNKNOWN};
use compiler::native_mir::{MirAllocKind, MirFfiOp, MirInst, MirTy, NativeBody, Terminator};
use std::collections::{HashMap, HashSet};

fn module_setup(name: &str) -> bool {
    name == "__module_setup"
        || name.strip_prefix("__module_setup_part").is_some_and(|s| {
            s.parse::<u32>().is_ok_and(|n| n > 0 && n.to_string() == s)
        })
}

pub fn static_externs(
    bodies: &[NativeBody],
    ids: &HashMap<String, u32>,
    startup: &[StartupOp],
    kinds: &[u8],
    declarations: &[(String, String)],
    bound: &HashSet<&str>,
) -> Result<Vec<StartupOp>, String> {
    let mut symbols = HashSet::new();
    for (_, symbol) in declarations {
        if !bound.contains(symbol.as_str()) {
            return Err(format!("--startup requires --extern for {symbol:?}"));
        }
        if !symbols.insert(symbol) {
            return Err(format!("ambiguous startup extern {symbol:?}"));
        }
    }

    let mut setup = HashMap::new();
    let mut initializers = HashMap::new();
    for body in bodies {
        if module_setup(&body.name) {
            let id = *ids.get(&body.name).ok_or("missing setup body ID")?;
            if setup.insert(id, body).is_some() {
                return Err("duplicate setup body ID".into());
            }
        } else if body.name.starts_with("__static_init$") && let Some(label) = body.entry {
            if let Some(&id) = ids.get(&body.name) {
                initializers.insert(label.0, id);
            }
        }
    }

    let mut result = Vec::new();
    let mut declared = 0;
    let mut addresses = 0;
    for op in startup {
        let StartupOp::Call { entry } = op else {
            result.push(*op);
            continue;
        };
        let Some(body) = setup.get(entry) else {
            result.push(*op);
            continue;
        };
        let mir = &body.mir;
        if !mir.blocks.iter().flat_map(|b| &b.insts).any(|i| matches!(i, MirInst::Ffi { .. })) {
            result.push(*op);
            continue;
        }
        if mir.name != body.name || !mir.params.is_empty() || mir.ret_ty != Some(MirTy::I64)
            || mir.ret_hi_ty.is_some() || mir.entry.0 != 0
        {
            return Err(format!("unsupported setup signature in {:?}", body.name));
        }

        // Coil emits all scalar initializers before the library operations.
        // Preserve the call/store pairs in order, even in a mixed setup part.
        let mut errors = HashSet::new();
        let mut panics = HashSet::new();
        for block in &mir.blocks {
            let mut rest = &block.insts[..];
            if block.id == mir.entry {
                while let [
                    MirInst::Call { dest, dest_hi: None, dest_more, target, args },
                    MirInst::StoreStatic { slot, value, .. }, tail @ ..
                ] = rest {
                    if !args.is_empty() || !dest_more.is_empty() || value != dest
                        || kinds.get(*slot as usize) != Some(&WORD_SCALAR)
                    {
                        return Err(format!("unsupported setup store to slot {slot}"));
                    }
                    let entry = *initializers.get(&target.0).ok_or("unexpected setup callee")?;
                    result.push(StartupOp::Init { entry, slot: *slot });
                    rest = tail;
                }
            }

            // Only the generated load/declare/address machinery and its
            // error paths can disappear. Never drop calls or scalar effects.
            let mut ffi = None;
            for inst in rest {
                if let MirInst::Ffi { dest, .. } = inst && ffi.replace(*dest).is_some() {
                    return Err("multiple loader operations in a single block".into());
                }
                match inst {
                    MirInst::Ffi { op: MirFfiOp::Load, .. } => {}
                    MirInst::Ffi { op: MirFfiOp::Declare, .. } => declared += 1,
                    MirInst::Ffi { op: MirFfiOp::Addr, .. } => addresses += 1,
                    MirInst::LoadStatic { slot, .. } | MirInst::StoreStatic { slot, .. }
                        if kinds.get(*slot as usize) == Some(&WORD_UNKNOWN) => {}
                    MirInst::Alloc { kind, .. } | MirInst::AllocAt { kind, .. }
                        if *kind == MirAllocKind::TUPLE => {}
                    MirInst::Const { .. } | MirInst::String { .. } | MirInst::Cast { .. }
                    | MirInst::HomeStore { .. } | MirInst::MatchPayload { .. }
                    | MirInst::ProductLoad { .. }
                    | MirInst::RcInc { .. } | MirInst::RcDec { .. } | MirInst::RcReuse { .. }
                    | MirInst::GcBarrier { .. } => {}
                    MirInst::Panic { .. } if matches!(block.term, Some(Terminator::Unreachable))
                        && panics.insert(block.id) => {}
                    _ => return Err(format!("unsupported extern setup in {:?}", body.name)),
                }
            }
            match (&block.term, ffi) {
                (Some(Terminator::JumpIfMatch { scrutinee, tag: 0, not_taken, .. }), Some(dest))
                    if *scrutinee == dest && errors.insert(*not_taken) => {}
                (Some(Terminator::Return { .. } | Terminator::Unreachable), None) => {}
                _ => return Err(format!("unexpected extern control flow in {:?}", body.name)),
            }
        }
        if errors != panics {
            return Err(format!("unexpected loader error paths in {:?}", body.name));
        }
    }
    if declared != declarations.len() || addresses != declared {
        return Err("extern startup does not match archive declarations".into());
    }
    Ok(result)
}
