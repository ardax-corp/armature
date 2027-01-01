//! Replace snapshot reads in a selected MIR closure before typed lowering.
//! The compiler host owns the startup metadata. No snapshot data or Coil
//! layout rules cross the typed backend boundary.
use common::{HeapSnapshot, SnapObject, SnapWord, StartupOp, WORD_POINTER, WORD_SCALAR};
use crate::typed::Tables;
use compiler::native_mir::{MirConst, MirInst, MirTy, NativeBody};
use std::collections::{BTreeMap, HashSet};

pub fn select(
    bodies: Vec<NativeBody>, names: &str, program: &coil_cli::LoadedArchive,
    prefix: Option<&str>, tables: &mut Tables,
) -> Result<Vec<NativeBody>, String> {
    // A writer outside the selected closure still makes a read mutable.
    let mut written = HashSet::new();
    let mut unproven = BTreeMap::new();
    for body in &bodies {
        let mut safe = None;
        for inst in body.mir.blocks.iter().flat_map(|b| &b.insts) {
            match inst {
                MirInst::StoreStatic { slot, .. } => { written.insert(*slot); }
                MirInst::LoadStatic { slot, dest } if prefix.is_some()
                    && program.static_word_kinds.get(*slot as usize) == Some(&WORD_POINTER) => {
                    // A pointer can escape or mutate without a StoreStatic.
                    let valid = safe.get_or_insert_with(|| body.mir.verify().is_ok()
                        && crate::table_reads::analyze(&body.mir).is_ok());
                    if !*valid || body.mir.ty(*dest) != MirTy::HeapRef {
                        unproven.entry(*slot).or_insert_with(|| body.name.clone());
                    }
                }
                _ => {}
            }
        }
    }
    let mut selected = crate::selection::select(bodies, names, Some(&HashSet::new()))?;
    if !written.is_empty() || !unproven.is_empty() {
        for inst in selected.iter().flat_map(|b| &b.mir.blocks).flat_map(|b| &b.insts) {
            let MirInst::LoadStatic { slot, .. } = inst else { continue };
            if written.contains(slot) {
                return Err(format!("cannot freeze mutable static slot {slot}"));
            }
            if let Some(name) = unproven.get(slot) {
                return Err(format!("cannot prove private table reads for static slot {slot} in {name}"));
            }
        }
    }
    *tables = freeze(&mut selected, &program.startup, &program.constants,
        &program.static_word_kinds, program.static_slots, prefix)?;
    Ok(selected)
}

enum Frozen {
    Scalar(MirConst),
    Table(usize),
}

// A reference from another static or object could provide an untracked writer.
// Count once per restore, saturating because only uniqueness matters.
fn references(snapshot: &HeapSnapshot) -> Vec<u8> {
    let mut counts = vec![0u8; snapshot.objects.len()];
    let mut visit = |word: &SnapWord| {
        if let SnapWord::Ref { index, .. } = *word {
            // HeapSnapshot::decode checked all object indices.
            let count = &mut counts[index as usize];
            *count = count.saturating_add(1);
        }
    };
    for (_, word) in &snapshot.statics { visit(word); }
    for obj in &snapshot.objects {
        match obj {
            SnapObject::String(_) | SnapObject::Bytes(_) => {}
            SnapObject::Array { words, .. } | SnapObject::Lanes { words, .. }
            | SnapObject::Enum { words, .. } | SnapObject::Instance { words, .. } =>
                words.iter().for_each(&mut visit),
        }
    }
    counts
}

fn table(snapshot: &HeapSnapshot, counts: &[u8], word: SnapWord) -> Result<Vec<i64>, String> {
    let bad = "expected an unaliased nonempty scalar word table";
    let SnapWord::Ref { index, err_bit: false } = word else { return Err(bad.into()) };
    if counts.get(index as usize) != Some(&1) { return Err(bad.into()); }
    let Some(SnapObject::Array { elem_kind: WORD_SCALAR, words }) = snapshot.objects.get(index as usize)
        else { return Err(bad.into()) };
    if words.is_empty() { return Err(bad.into()); }
    words.iter().map(|w| match w {
        SnapWord::Raw(bits) => Ok(*bits as i64),
        _ => Err(bad.into()),
    }).collect()
}

fn freeze(
    selected: &mut [NativeBody], startup: &[StartupOp], pool: &[u64], kinds: &[u8], count: u32,
    prefix: Option<&str>,
) -> Result<Tables, String> {
    let mut tables = Tables::default();
    let mut slots = BTreeMap::new();
    for body in &*selected {
        for inst in body.mir.blocks.iter().flat_map(|b| &b.insts) {
            let (slot, dest) = match *inst {
                MirInst::LoadStatic { slot, dest } => (slot, dest),
                MirInst::StoreStatic { slot, .. } =>
                    return Err(format!("cannot freeze a write to static slot {slot}")),
                _ => continue,
            };
            let ty = body.mir.ty(dest);
            let kind = if ty == MirTy::HeapRef && prefix.is_some() { WORD_POINTER } else { WORD_SCALAR };
            if slot >= count || kinds.get(slot as usize) != Some(&kind) {
                return Err(format!("expected a scalar static slot, got {slot}"));
            }
            if !matches!(ty, MirTy::I64 | MirTy::F64 | MirTy::Bool | MirTy::HeapRef)
                || (ty == MirTy::HeapRef && prefix.is_none())
                || slots.insert(slot, (ty, None)).is_some_and(|(prev, _)| prev != ty)
            {
                return Err(format!("invalid or conflicting type for static slot {slot}"));
            }
        }
    }
    if slots.is_empty() { return Ok(tables); }

    for op in startup {
        // Even an initializer for a different slot could write a selected one.
        let StartupOp::Restore { at } = *op else {
            return Err("cannot freeze statics with dynamic startup code".into());
        };
        let words = pool.get(at as usize..).ok_or("bad snapshot offset")?;
        let snapshot = HeapSnapshot::decode(words).map_err(|e| format!("bad snapshot: {e:?}"))?;
        let mut counts = None;
        for &(slot, word) in &snapshot.statics {
            let Some((ty, value)) = slots.get_mut(&slot) else { continue };
            if value.is_some() { return Err(format!("repeated snapshot slot {slot}")); }
            if *ty == MirTy::HeapRef {
                let name = format!("{}{slot}", prefix.unwrap());
                let counts = counts.get_or_insert_with(|| references(&snapshot));
                let words = table(&snapshot, counts, word)?;
                *value = Some(Frozen::Table(tables.data.len()));
                tables.data.push((name, words));
                continue;
            }
            let SnapWord::Raw(bits) = word else {
                return Err(format!("non-scalar snapshot slot {slot}"));
            };
            let c = match ty {
                MirTy::I64 => MirConst::I64(bits as i64),
                MirTy::F64 => MirConst::F64(bits),
                MirTy::Bool => MirConst::Bool(bits & 255 == 1),
                _ => unreachable!(),
            };
            *value = Some(Frozen::Scalar(c));
        }
    }
    if let Some((&slot, _)) = slots.iter().find(|(_, (_, c))| c.is_none()) {
        return Err(format!("no snapshot for static slot {slot}"));
    }
    // Preserve the original result IDs and source positions. Do not mutate
    // any body until every read in the group has been validated.
    for (i, body) in selected.iter_mut().enumerate() {
        let mut has_tables = false;
        for inst in body.mir.blocks.iter_mut().flat_map(|b| &mut b.insts) {
            if let MirInst::LoadStatic { slot, dest } = *inst {
                match slots[&slot].1.as_ref().unwrap() {
                    Frozen::Scalar(c) => *inst = MirInst::Const { dest, c: *c },
                    Frozen::Table(id) => {
                        tables.reads.insert((i, dest), *id);
                        has_tables = true;
                    }
                }
            }
        }
        if has_tables {
            tables.skipped.insert(i, crate::table_reads::analyze(&body.mir)?);
        }
    }
    Ok(tables)
}

#[cfg(test)]
#[path = "frozen_tests.rs"]
mod tests;
