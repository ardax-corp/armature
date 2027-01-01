//! Optional host tooling for trusted .ccoil files. Coil owns archive validation
//! and serialization. Armature's Coil adapter owns all instruction lowering.
mod setup;
mod selection;
mod locations;
use selection::select;

use compiler::native_mir::{MirAllocKind, MirInst, MirTy, NativeBody, archive};
use std::collections::{HashMap, HashSet};
use std::env;
use std::io::{self, Write};
use std::process::ExitCode;

// A region import carries its archive name and scalar parameter types.
// The context and boxed result are implicit in the provider's ABI.
fn region_import(body: &NativeBody) -> Result<(u32, String), String> {
    let name = &body.name;
    let mir = &body.mir;
    let label = body.entry.map(|entry| entry.0).filter(|&id| id != u32::MAX)
        .ok_or_else(|| format!("no entry label for {name:?}"))?;
    if mir.name.is_empty() || name.strip_suffix("$region") != Some(mir.name.as_str())
        || name.contains(',') || name.chars().any(char::is_control)
        || mir.ret_ty != Some(MirTy::HeapRef) || mir.ret_layout != MirTy::HeapRef.layout()
        || mir.ret_hi_ty.is_some() || !mir.ret_more_tys.is_empty() || mir.region_allocs.is_empty()
    {
        return Err(format!("expected a boxed region constructor, got {name:?}"));
    }
    let mut allocations = 0;
    for inst in mir.blocks.iter().flat_map(|block| &block.insts) {
        if let MirInst::Alloc { dest, kind, .. } = inst {
            if !matches!(kind, MirAllocKind::Object { .. } | MirAllocKind::Enum { .. })
                || !mir.region_allocs.contains(dest)
            {
                return Err(format!("unsupported allocation in region constructor {name:?}"));
            }
            allocations += 1;
        }
    }
    if allocations != mir.region_allocs.len() {
        return Err(format!("inconsistent region allocations in {name:?}"));
    }
    let mut descriptor = format!("{label},{name}");
    for param in &mir.params {
        descriptor.push_str(match mir.types.get(param.index()) {
            Some(MirTy::I64) => ",i64",
            Some(MirTy::F64) => ",f64",
            Some(MirTy::Bool) => ",bool",
            _ => return Err(format!("expected scalar region parameters in {name:?}")),
        });
    }
    Ok((label, descriptor))
}

// Scalar and pair imports name the original entry. Wider direct returns
// name a $words twin. Exclude consuming twins even when the final suffix
// is $words and all the machine carriers match.
fn borrowed_import(body: &NativeBody, allow_wide: bool) -> Result<(u32, String), String> {
    let name = &body.name;
    let mir = &body.mir;
    let label = body.entry.map(|entry| entry.0).filter(|&id| id != u32::MAX)
        .ok_or_else(|| format!("no entry label for {name:?}"))?;
    let base = if mir.ret_more_tys.is_empty() {
        name.as_str()
    } else if allow_wide && mir.ret_hi_ty.is_some() && mir.ret_more_tys.len() <= common::PACKED_KIND_WORDS - 2 {
        name.strip_suffix(common::WORDS_TWIN_SUFFIX).unwrap_or_default()
    } else {
        return Err(format!("expected a borrowed entry, got {name:?}"));
    };
    if base.is_empty() || base.contains(['$', ',']) || name != &mir.name || name.chars().any(char::is_control)
        || mir.emit_refusal.is_some() || mir.opaque_words || !mir.region_allocs.is_empty()
    {
        return Err(format!("expected a borrowed entry, got {name:?}"));
    }
    let field = |ty| match ty {
        Some(MirTy::I64) => Ok("i64"),
        Some(MirTy::F64) => Ok("f64"),
        Some(MirTy::Bool) => Ok("bool"),
        _ => Err(format!("expected scalar result fields in {name:?}")),
    };
    let first = field(mir.ret_ty)?;
    let mut descriptor = format!("{label},{name},{first}");
    if let Some(high) = mir.ret_hi_ty {
        // Format 35 has three layouts. The compiler exposes the two
        // single-word layouts via MirTy, but keeps TwoSlot private.
        if mir.ret_layout == MirTy::I64.layout() || mir.ret_layout == MirTy::NicheOpt.layout() {
            return Err(format!("expected a two-slot result in {name:?}"));
        }
        for ty in std::iter::once(high).chain(mir.ret_more_tys.iter().copied()) {
            descriptor.push('+');
            descriptor.push_str(field(Some(ty))?);
        }
    } else if mir.ret_layout != MirTy::I64.layout() {
        return Err(format!("expected a one-word result in {name:?}"));
    }
    for param in &mir.params {
        descriptor.push_str(match mir.types.get(param.index()) {
            Some(MirTy::I64) => ",i64",
            Some(MirTy::F64) => ",f64",
            Some(MirTy::Bool) => ",bool",
            Some(MirTy::HeapRef) => ",ref",
            _ => return Err(format!("expected scalar or borrowed parameters in {name:?}")),
        });
    }
    Ok((label, descriptor))
}

#[cfg(test)]
mod test_layout;

#[test]
fn borrowed_word_import_contract() {
    use compiler::native_mir::{Label, MirFunc, ValueId};
    let mut mir = MirFunc::new("reading$words");
    mir.types.push(MirTy::HeapRef);
    mir.params.push(ValueId(0));
    mir.ret_ty = Some(MirTy::I64);
    mir.ret_hi_ty = Some(MirTy::I64);
    mir.ret_more_tys = vec![MirTy::Bool, MirTy::F64];
    let mut body = test_layout::two_slot(NativeBody {
        name: mir.name.clone(), entry: Some(Label(9)), mir,
    });
    assert_eq!(borrowed_import(&body, true).unwrap().1, "9,reading$words,i64+i64+bool+f64,ref");
    assert!(borrowed_import(&body, false).is_err()); // option tag cannot hide extra results
    body.name = "alias$words".into();
    assert!(borrowed_import(&body, true).is_err());
    for name in ["$words", "reading", "reading$own$words", "reading$region$words", "reading$words$words"] {
        body.name = name.into();
        body.mir.name = name.into();
        assert!(borrowed_import(&body, true).is_err());
    }
    body.name = "reading$words".into();
    body.mir.name = body.name.clone();
    body.mir.ret_more_tys[1] = MirTy::HeapRef;
    assert!(borrowed_import(&body, true).is_err());
    body.mir.ret_more_tys = vec![MirTy::Bool; 14];
    assert!(borrowed_import(&body, true).is_ok());
    body.mir.ret_more_tys.push(MirTy::I64);
    assert!(borrowed_import(&body, true).is_err());
    body.mir.ret_more_tys.truncate(1);
    body.mir.ret_hi_ty = None;
    assert!(borrowed_import(&body, true).is_err());
    body.mir.ret_hi_ty = Some(MirTy::I64);
    body.mir.ret_more_tys.clear();
    assert!(borrowed_import(&body, true).is_err());
}

// Only index names that the driver asks about. A capture is identified by
// its constructor in MIR, independent of generated names and source offsets.
fn resolve(
    bodies: &[NativeBody], requests: &[String], options: &mut HashMap<String, usize>,
) -> Result<(Vec<String>, HashSet<u32>), String> {
    let mut wanted = HashMap::new();
    let mut specs = Vec::with_capacity(requests.len());
    for request in requests {
        let (kind, value) = request.split_once(':').ok_or("invalid binding request")?;
        if let Some(name) = value.strip_prefix('@') {
            wanted.insert(name, None);
        }
        specs.push((kind, value));
    }
    if !wanted.is_empty() {
        for body in bodies {
            if let Some(slot) = wanted.get_mut(body.name.as_str()) {
                if slot.replace(body).is_some() {
                    return Err(format!("ambiguous function {:?}", body.name));
                }
            }
        }
    }
    let mut labels = Vec::with_capacity(specs.len());
    let mut imports = HashSet::new();
    for (kind, value) in specs {
        if matches!(kind, "region" | "borrowed" | "option") {
            let name = value.strip_prefix('@').ok_or("expected a runtime import name")?;
            let body = wanted[name].ok_or_else(|| format!("missing function {name:?}"))?;
            let (label, descriptor) = if kind == "region" {
                region_import(body)?
            } else {
                borrowed_import(body, kind == "borrowed")?
            };
            if !imports.insert(label) {
                return Err(format!("duplicate {kind} import {name:?}"));
            }
            if kind == "option" {
                if body.mir.ret_hi_ty != Some(MirTy::I64) {
                    return Err(format!("expected a second I64 tag word in {name:?}"));
                }
                options.insert(name.to_owned(), options.len());
            }
            labels.push(descriptor);
            continue;
        }
        let label = if let Some(name) = value.strip_prefix('@') {
            let body = wanted[name].ok_or_else(|| format!("missing function {name:?}"))?;
            if matches!(kind, "capture-in" | "capture-all-in" | "factory") {
                let mut seen = HashSet::new();
                let mut found = Vec::new();
                for inst in body.mir.blocks.iter().flat_map(|block| &block.insts) {
                    if let MirInst::Alloc {
                        kind: MirAllocKind::Fn { target, mask: 0, .. }, elems, ..
                    } = inst && !elems.is_empty() {
                        if seen.insert(target.0) {
                            found.push(target.0.to_string());
                            if kind == "factory" {
                                found.push(elems.len().to_string());
                            }
                        }
                    }
                }
                if found.is_empty() {
                    return Err(format!("no captured target in {name:?}"));
                }
                if kind == "factory" {
                    let entry = body.entry.ok_or_else(|| format!("no entry label for {name:?}"))?;
                    found.insert(0, entry.0.to_string());
                }
                if kind == "capture-in" && found.len() > 1 {
                    return Err(format!("multiple captured targets in {name:?}; use --capture LABEL or --capture-all-in"));
                }
                labels.push(found.join(","));
                continue;
            } else {
                body.entry.ok_or_else(|| format!("no entry label for {name:?}"))?.0
            }
        } else {
            value.parse::<u32>().map_err(|_| format!("invalid {kind} label {value:?}"))?
        };
        if kind == "import" {
            imports.insert(label);
        }
        labels.push(label.to_string());
    }
    Ok((labels, imports))
}

// Startup records use archive body IDs, not the labels encoded in MIR calls.
// Add their bodies as roots before traversing normal dependencies.
fn startup_roots(
    selection: &str, startup: &[common::StartupOp], ids: &HashMap<String, u32>,
) -> Result<String, String> {
    use common::StartupOp;
    let mut roots = selection.to_owned();
    let mut seen: HashSet<_> = selection.split(',').collect();
    // Keep auxiliary storage proportional to startup, not the entire program.
    let mut entries = HashMap::new();
    for op in startup {
        if let StartupOp::Call { entry } | StartupOp::Init { entry, .. } = op {
            entries.insert(*entry, None);
        }
    }
    for (name, id) in ids {
        if let Some(slot) = entries.get_mut(id) && slot.replace(name.as_str()).is_some() {
            return Err(format!("duplicate startup body ID {id}"));
        }
    }
    for op in startup {
        if let StartupOp::Call { entry } | StartupOp::Init { entry, .. } = op {
            let name = entries[entry].ok_or_else(|| format!("missing startup body {entry}"))?;
            if name.is_empty() || name.contains([',', '\0', '\n', '\r']) {
                return Err("unsupported startup name".into());
            }
            if seen.insert(name) {
                roots.push(',');
                roots.push_str(name);
            }
        }
    }
    Ok(roots)
}

// Keep archive decoding in the compiler's library. Only pass raw words
// referenced by selected bodies to the target-independent Coil writer.
fn snapshot_map(
    path: &str, prefix: &str, selected: &[NativeBody], startup: &[common::StartupOp],
    pool: &[u64], kinds: &[u8], count: u32, startup_ids: Option<&HashMap<String, u32>>,
) -> Result<(), String> {
    use common::{HeapSnapshot, SnapWord, StartupOp, WORD_SCALAR};
    let mut slots = std::collections::BTreeMap::new();
    for body in selected {
        let mir = &body.mir;
        for inst in mir.blocks.iter().flat_map(|b| &b.insts) {
            let (slot, id) = match *inst {
                MirInst::LoadStatic { slot, dest } => (slot, dest),
                MirInst::StoreStatic { slot, value, .. } => (slot, value),
                _ => continue,
            };
            if slot >= count {
                return Err(format!("invalid static slot {slot}"));
            }
            // Extern handles also use LoadStatic. Leave those unbound for
            // the Coil reader, which checks the whole extern call sequence
            // and rejects any other access to an unbound slot.
            if kinds.get(slot as usize) != Some(&WORD_SCALAR) {
                continue;
            }
            let ty = match mir.ty(id) {
                MirTy::I64 => "i64",
                MirTy::F64 => "f64",
                MirTy::Bool => "bool",
                _ => return Err(format!("non-scalar MIR static slot {slot}")),
            };
            if slots.insert(slot, (ty, None)).is_some_and(|(prev, _)| prev != ty) {
                return Err(format!("inconsistent types for static slot {slot}"));
            }
        }
    }
    let mut entries = HashMap::new();
    if let Some(ids) = startup_ids {
        for (index, body) in selected.iter().enumerate() {
            if let Some(id) = ids.get(&body.name) {
                entries.insert(*id, index);
            }
        }
    }
    let mut steps = Vec::new();
    for op in startup {
        match *op {
            StartupOp::Call { entry } | StartupOp::Init { entry, .. } if startup_ids.is_some() => {
                let index = *entries.get(&entry).ok_or_else(|| format!("missing startup body {entry}"))?;
                let mir = &selected[index].mir;
                if !mir.params.is_empty() || mir.ret_hi_ty.is_some() {
                    return Err(format!("unsupported startup signature for body {entry}"));
                }
                if let StartupOp::Init { slot, .. } = *op {
                    if slot >= count || kinds.get(slot as usize) != Some(&WORD_SCALAR) {
                        return Err(format!("unsupported startup slot {slot}"));
                    }
                    let ty = match mir.ret_ty {
                        Some(MirTy::I64) => "i64",
                        Some(MirTy::F64) => "f64",
                        Some(MirTy::Bool) => "bool",
                        _ => return Err(format!("unsupported initializer result for slot {slot}")),
                    };
                    if slots.entry(slot).or_insert((ty, None)).0 != ty {
                        return Err(format!("inconsistent initializer type for slot {slot}"));
                    }
                    steps.push(format!("init\t{index}\t{slot}"));
                } else {
                    steps.push(format!("call\t{index}"));
                }
            }
            StartupOp::Init { slot, .. } if slots.contains_key(&slot) =>
                return Err(format!("static slot {slot} requires startup code")),
            StartupOp::Restore { at } if !slots.is_empty() => {
                let words = pool.get(at as usize..).ok_or("bad snapshot offset")?;
                let snapshot = HeapSnapshot::decode(words).map_err(|e| format!("bad snapshot: {e:?}"))?;
                for (slot, word) in snapshot.statics {
                    let Some((_, value)) = slots.get_mut(&slot) else { continue };
                    let SnapWord::Raw(bits) = word else {
                        return Err(format!("non-scalar snapshot slot {slot}"));
                    };
                    if startup_ids.is_some() && !steps.is_empty() {
                        // A restore after a call must stay in program order.
                        steps.push(format!("restore\t{}\t{slot}", bits as i64));
                    } else if value.replace(bits as i64).is_some() {
                        return Err(format!("repeated snapshot slot {slot}"));
                    }
                }
            }
            _ => {}
        }
    }
    let file = std::fs::File::create_new(path).map_err(|e| e.to_string())?;
    let mut out = io::BufWriter::new(file);
    for (slot, (ty, value)) in slots {
        let bits = match value {
            Some(bits) => bits.to_string(),
            None if startup_ids.is_some() => "zero".to_string(),
            None => return Err(format!("no snapshot for static slot {slot}")),
        };
        writeln!(out, "{slot}\t{prefix}{slot}\t{ty}\t{bits}").map_err(|e| e.to_string())?;
    }
    if startup_ids.is_some() {
        writeln!(out, "startup\t{prefix}init").map_err(|e| e.to_string())?;
        for step in steps {
            writeln!(out, "{step}").map_err(|e| e.to_string())?;
        }
    }
    out.flush().map_err(|e| e.to_string())
}

fn run() -> Result<(), String> {
    let args: Vec<_> = env::args().skip(1).collect();
    let (map, args) = match args.as_slice() {
        [flag, file, rest @ ..] if flag == "--line-map" => (Some(file), rest),
        rest => (None, rest),
    };
    let mut bound = HashSet::new();
    let mut args = args;
    while let [flag, name, rest @ ..] = args {
        if flag != "--bound-extern" {
            break;
        }
        bound.insert(name.as_str());
        args = rest;
    }
    let (snapshot, args) = match args {
        [flag, file, prefix, rest @ ..] if flag == "--snapshot-map" || flag == "--startup-map" => {
            if prefix.is_empty() || !prefix.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_')
                || prefix.as_bytes()[0].is_ascii_digit()
            {
                return Err("expected an identifier prefix for static storage".into());
            }
            (Some((file, prefix, flag == "--startup-map")), rest)
        }
        rest => (None, rest),
    };
    let (option_file, args) = match args {
        [flag, file, rest @ ..] if flag == "--option-bodies" => (Some(file), rest),
        rest => (None, rest),
    };
    let (path, selection, output) = match args {
        [path, names] => (path, names, None),
        [path, flag, names, file, requests @ ..]
            if matches!(flag.as_str(), "--closure" | "--select") && names != "--list" =>
        {
            (path, names, Some((file, flag == "--closure", requests)))
        }
        _ => return Err("expected ARCHIVE.ccoil and names, --list or --closure/--select NAMES FILE [BINDING...]".into()),
    };
    if option_file.is_some() && output.is_none() {
        return Err("--option-bodies requires --select or --closure".into());
    }
    // Release the outer archive before decoding all MIR instructions.
    let (section, memory, scopes, debug, state) = {
        let program = coil_cli::try_load_archive(path).map_err(|why| match why {
            coil_cli::LoadErr::Version(version) => format!(
                "unsupported archive {}.{}. Rebuild the selector with matching Coil sources",
                version >> 16,
                version & 0xffff
            ),
            other => format!("cannot read Coil archive {path:?}: {other:?}"),
        })?;
        let mut debug = program.debug;
        let scopes = if map.is_some() {
            debug.inline_scopes.clone()
        } else {
            std::mem::take(&mut debug.inline_scopes)
        };
        let state = snapshot.map(|(file, prefix, dynamic)| (file, prefix, dynamic, program.startup,
            program.constants, program.static_word_kinds, program.static_slots, program.externs));
        (program.native_mir, program.memory, scopes, map.map(|_| debug), state)
    };
    let (mut bodies, ids) = archive::decode_executable(&section, memory)?;
    drop(section);
    let mut out = io::BufWriter::new(io::stdout().lock());
    if selection == "--list" {
        for body in bodies {
            let label = body.entry.map_or_else(|| "-".into(), |l| l.0.to_string());
            writeln!(out, "{label}\t{}", body.name).map_err(|e| e.to_string())?;
        }
    } else {
        let mut options = HashMap::new();
        let requests = output.map_or(&[][..], |(_, _, specs)| specs);
        let (labels, imports) = resolve(&bodies, requests, &mut options)?;
        if option_file.is_some() == options.is_empty() {
            return Err("option imports and --option-bodies must be supplied together".into());
        }
        let traverse = output.is_some_and(|(_, closure, _)| closure);
        let mut state = state;
        if let Some((_, _, true, startup, _, kinds, _, declarations)) = &mut state
            && !declarations.is_empty()
        {
            *startup = setup::static_externs(&bodies, &ids, startup, kinds, declarations, &bound)?;
        }
        let roots;
        let selection = if let Some((_, _, true, startup, ..)) = &state {
            if !traverse {
                return Err("--startup requires --closure".into());
            }
            roots = startup_roots(selection, startup, &ids)?;
            &roots
        } else {
            selection
        };
        // The Coil reader checks every return before accepting a tag release.
        // Move only the requested providers into the proof section, keeping
        // their code and dependencies out of the caller's closure.
        let mut providers = Vec::with_capacity(options.len());
        if option_file.is_some() {
            providers.extend(bodies.extract_if(.., |body| options.contains_key(&body.name)));
            providers.sort_unstable_by_key(|body| options[&body.name]);
        }
        let selected = select(bodies, selection, traverse.then_some(&imports))?;
        if let Some(file) = option_file {
            let proof = archive::encode(&providers, &ids, &scopes);
            std::fs::File::create_new(file)
                .and_then(|mut f| f.write_all(&proof))
                .map_err(|e| e.to_string())?;
        }
        drop(providers);
        if let Some((file, prefix, dynamic, startup, pool, kinds, count, _)) = state {
            snapshot_map(file, prefix, &selected, &startup, &pool, &kinds, count, dynamic.then_some(&ids))?;
        }
        // Preserve source coordinates separately from the executable section.
        // Key calls and static accesses by their original result IDs.
        if let (Some(file), Some(debug)) = (map, debug) {
            let writer = std::fs::File::create_new(file).map_err(|e| e.to_string())?;
            let mut rows = io::BufWriter::new(writer);
            locations::write(&mut rows, &selected, &debug)?;
            rows.flush().map_err(|e| e.to_string())?;
        }
        let section = archive::encode(&selected, &ids, &scopes);
        if let Some((file, _, _)) = output {
            std::fs::File::create_new(file)
                .and_then(|mut f| f.write_all(&section))
                .map_err(|e| e.to_string())?;
            for (i, body) in selected.iter().enumerate() {
                write!(out, "{}{}", if i == 0 { "" } else { "," }, body.name)
                    .map_err(|e| e.to_string())?;
            }
            for label in labels {
                write!(out, "\n{label}").map_err(|e| e.to_string())?;
            }
        } else {
            out.write_all(&section).map_err(|e| e.to_string())?;
        }
    }
    out.flush().map_err(|e| e.to_string())
}

fn main() -> ExitCode {
    match run() {
        Ok(()) => ExitCode::SUCCESS,
        Err(message) => {
            eprintln!("armature-select: {message}");
            ExitCode::FAILURE
        }
    }
}

// Keep the Coil product reader and region allocator in sync with the runtime.
const _: () = {
    use common::memory_layout as layout;
    use common::rt_layout::{COUNT_IMMORTAL, ENUM_INLINE_ARITY, PRODUCT_SLOTS, layout_value};
    let p = PRODUCT_SLOTS;
    assert!(COUNT_IMMORTAL == u32::MAX && ENUM_INLINE_ARITY == 4);
    assert!(layout_value(layout::HEADER_COUNT) == 4);
    assert!(layout_value(layout::ENUM_SIZE) == 72);
    assert!(layout_value(layout::INSTANCE_SIZE) == 72);
    assert!(layout_value(layout::INSTANCE_TYPE_ID_AT) == 8);
    assert!(layout_value(layout::WIDE_TAIL_AT) == 56);
    assert!(layout_value(layout::WIDE_SIZE) == 136);
    assert!(layout_value(layout::STORE_KINDS_AT) == 20);
    assert!(layout_value(layout::STORE_SPILL_CAP_AT) == 40);
    assert!(layout_value(layout::STORE_SPILL_KINDS_AT) == 48);
    assert!(common::native_alloc::ALLOC_LANES == 8);
    assert!(common::native_alloc::ALLOC_ENUM == 2);
    assert!(common::PACKED_KIND_WORDS == 16);
    assert!(common::WORD_SCALAR == 1 && common::WORD_POINTER == 2 && common::WORD_BYTE == 3);
    assert!(common::native_alloc::ALLOC_OBJECT == 3);
    assert!(common::rt_layout::NATIVE_CTX_BAIL == 0);
    assert!(common::rt_layout::NATIVE_CTX_RET_HI == 32);
    assert!(p.kind_at == 0 && p.kind == 2 && p.enum_kind == 3);
    assert!(p.enum_tag_at == 8);
    assert!(p.storage_at == 16 && p.inline_tag == 0 && p.spill_tag == 1);
    assert!(p.inline_len_at == 17 && p.inline_slots_at == 24);
    assert!(p.spill_ptr_at == 24 && p.spill_len_at == 32);
};
