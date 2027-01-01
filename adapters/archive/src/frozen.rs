//! Replace snapshot reads in a selected MIR closure before typed lowering.
//! The compiler host owns the startup metadata. No snapshot data or Coil
//! layout rules cross the typed backend boundary.
use common::{HeapSnapshot, SnapWord, StartupOp, WORD_SCALAR};
use compiler::native_mir::{MirConst, MirInst, MirTy, NativeBody};
use std::collections::{BTreeMap, HashSet};

pub fn select(
    bodies: Vec<NativeBody>, names: &str, program: &coil_cli::LoadedArchive,
) -> Result<Vec<NativeBody>, String> {
    // A writer outside the selected closure still makes a read mutable.
    let mut written = HashSet::new();
    for inst in bodies.iter().flat_map(|b| &b.mir.blocks).flat_map(|b| &b.insts) {
        if let MirInst::StoreStatic { slot, .. } = inst {
            written.insert(*slot);
        }
    }
    let mut selected = crate::selection::select(bodies, names, Some(&HashSet::new()))?;
    if !written.is_empty() {
        for inst in selected.iter().flat_map(|b| &b.mir.blocks).flat_map(|b| &b.insts) {
            if let MirInst::LoadStatic { slot, .. } = inst && written.contains(slot) {
                return Err(format!("cannot freeze mutable static slot {slot}"));
            }
        }
    }
    freeze(&mut selected, &program.startup, &program.constants,
        &program.static_word_kinds, program.static_slots)?;
    Ok(selected)
}

fn freeze(
    selected: &mut [NativeBody], startup: &[StartupOp], pool: &[u64], kinds: &[u8], count: u32,
) -> Result<(), String> {
    let mut slots = BTreeMap::new();
    for body in &*selected {
        for inst in body.mir.blocks.iter().flat_map(|b| &b.insts) {
            let (slot, dest) = match *inst {
                MirInst::LoadStatic { slot, dest } => (slot, dest),
                MirInst::StoreStatic { slot, .. } =>
                    return Err(format!("cannot freeze a write to static slot {slot}")),
                _ => continue,
            };
            if slot >= count || kinds.get(slot as usize) != Some(&WORD_SCALAR) {
                return Err(format!("expected a scalar static slot, got {slot}"));
            }
            let ty = body.mir.ty(dest);
            if !matches!(ty, MirTy::I64 | MirTy::F64 | MirTy::Bool)
                || slots.insert(slot, (ty, None)).is_some_and(|(prev, _)| prev != ty)
            {
                return Err(format!("invalid or conflicting type for static slot {slot}"));
            }
        }
    }
    if slots.is_empty() { return Ok(()); }

    for op in startup {
        // Even an initializer for a different slot could write a selected one.
        let StartupOp::Restore { at } = *op else {
            return Err("cannot freeze statics with dynamic startup code".into());
        };
        let words = pool.get(at as usize..).ok_or("bad snapshot offset")?;
        let snapshot = HeapSnapshot::decode(words).map_err(|e| format!("bad snapshot: {e:?}"))?;
        for (slot, word) in snapshot.statics {
            let Some((ty, value)) = slots.get_mut(&slot) else { continue };
            let SnapWord::Raw(bits) = word else {
                return Err(format!("non-scalar snapshot slot {slot}"));
            };
            let c = match ty {
                MirTy::I64 => MirConst::I64(bits as i64),
                MirTy::F64 => MirConst::F64(bits),
                MirTy::Bool => MirConst::Bool(bits & 255 == 1),
                _ => unreachable!(),
            };
            if value.replace(c).is_some() {
                return Err(format!("repeated snapshot slot {slot}"));
            }
        }
    }
    if let Some((&slot, _)) = slots.iter().find(|(_, (_, c))| c.is_none()) {
        return Err(format!("no snapshot for static slot {slot}"));
    }
    // Preserve the original result IDs and source positions. Do not mutate
    // any body until every read in the group has been validated.
    for body in selected {
        for inst in body.mir.blocks.iter_mut().flat_map(|b| &mut b.insts) {
            if let MirInst::LoadStatic { slot, dest } = *inst {
                *inst = MirInst::Const { dest, c: slots[&slot].1.unwrap() };
            }
        }
    }
    Ok(())
}

#[cfg(test)]
#[path = "frozen_tests.rs"]
mod tests;
