//! Optional host tooling for trusted .ccoil files. Coil owns archive validation
//! and serialization. Armature's Coil adapter owns all instruction lowering.
use compiler::native_mir::{MirAllocKind, MirInst, NativeBody, archive};
use std::collections::{HashMap, HashSet};
use std::env;
use std::io::{self, Write};
use std::process::ExitCode;

// Only index names that the driver asks about. A capture is identified by
// its constructor in MIR, independent of generated names and source offsets.
fn resolve(bodies: &[NativeBody], requests: &[String]) -> Result<(Vec<String>, HashSet<u32>), String> {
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

fn select(
    bodies: Vec<NativeBody>,
    names: &str,
    imports: Option<&HashSet<u32>>,
) -> Result<Vec<NativeBody>, String> {
    let mut order = HashMap::new();
    for (index, name) in names.split(',').enumerate() {
        if name.is_empty() || order.insert(name, index).is_some() {
            return Err(format!("empty or repeated function name {name:?}"));
        }
    }
    let mut roots = vec![None; order.len()];
    let mut labels = HashMap::new();
    for (i, body) in bodies.iter().enumerate() {
        if let Some(&slot) = order.get(body.name.as_str()) {
            if roots[slot].replace(i).is_some() {
                return Err(format!("ambiguous function {:?}", body.name));
            }
        }
        if imports.is_some() && let Some(label) = body.entry {
            if labels.insert(label.0, i).is_some() {
                return Err(format!("duplicate MIR entry label {}", label.0));
            }
        }
    }
    // Taking a body marks it visited before inspecting its calls. The output
    // doubles as a FIFO worklist, including for mutually recursive functions.
    let mut bodies: Vec<_> = bodies.into_iter().map(Some).collect();
    let mut selected = Vec::with_capacity(roots.len());
    for (name, root) in names.split(',').zip(roots) {
        let i = root.ok_or_else(|| format!("missing function {name:?}"))?;
        selected.push(bodies[i].take().unwrap());
    }
    if let Some(imports) = imports {
        let mut pending = Vec::new();
        let mut next = 0;
        while next < selected.len() {
            let body = &selected[next];
            for inst in body.mir.blocks.iter().flat_map(|block| &block.insts) {
                // A function value names its body at construction. Calls
                // through a parameter alone carry no static target label.
                let target = match inst {
                    MirInst::Call { target, .. }
                    | MirInst::Alloc { kind: MirAllocKind::Fn { target, .. }, .. } => target,
                    _ => continue,
                };
                if imports.contains(&target.0) {
                    continue;
                }
                let index = labels.get(&target.0).ok_or_else(|| {
                    format!("missing MIR dependency {} in {:?}", target.0, body.name)
                })?;
                if let Some(callee) = bodies[*index].take() {
                    if callee.name.is_empty() || callee.name.contains([',', '\0', '\n', '\r']) {
                        return Err(format!("unsupported callee name {:?}", callee.name));
                    }
                    pending.push(callee);
                }
            }
            selected.append(&mut pending);
            next += 1;
        }
    }
    Ok(selected)
}

fn run() -> Result<(), String> {
    let args: Vec<_> = env::args().skip(1).collect();
    let (map, args) = match args.as_slice() {
        [flag, file, rest @ ..] if flag == "--line-map" => (Some(file), rest),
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
    // Release the outer archive before decoding all MIR instructions.
    let (section, memory, scopes, debug) = {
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
        (program.native_mir, program.memory, scopes, map.map(|_| debug))
    };
    let (bodies, ids) = archive::decode_executable(&section, memory)?;
    drop(section);
    let mut out = io::BufWriter::new(io::stdout().lock());
    if selection == "--list" {
        for body in bodies {
            let label = body.entry.map_or_else(|| "-".into(), |l| l.0.to_string());
            writeln!(out, "{label}\t{}", body.name).map_err(|e| e.to_string())?;
        }
    } else {
        let (labels, imports) = resolve(&bodies, output.map_or(&[][..], |(_, _, specs)| specs))?;
        let traverse = output.is_some_and(|(_, closure, _)| closure);
        let selected = select(bodies, selection, traverse.then_some(&imports))?;
        // Preserve source coordinates separately from the executable section.
        // Match direct calls by selected body ID, never by layout order.
        if let (Some(file), Some(debug)) = (map, debug) {
            let writer = std::fs::File::create_new(file).map_err(|e| e.to_string())?;
            let mut rows = io::BufWriter::new(writer);
            let targets: HashMap<_, _> = selected.iter().enumerate()
                .filter_map(|(i, b)| b.entry.map(|label| (label.0, i))).collect();
            for (id, body) in selected.iter().enumerate() {
                let position = |loc| {
                    let (_, outer) = debug.inline_frames(loc);
                    let (file, line) = debug.line_of(outer)?;
                    let path = debug.source_files.get(file as usize)?;
                    (line.is_known() && !path.is_empty()).then_some((path, line.line, line.column as u64 + 1))
                };
                let mut record = |target: i64, (path, line, col): (&String, u32, u64)| {
                    if path.contains(['\t', '\n', '\r', '\0']) {
                        return Err("unsupported control character in debug path".to_string());
                    }
                    writeln!(rows, "{id}\t{target}\t{line}\t{col}\t{path}").map_err(|e| e.to_string())
                };
                let mir = &body.mir;
                // The archive has no separate function declaration span.
                // Use the earliest known outer location as an entry anchor.
                if let Some(first) = mir.value_locs.values().chain(mir.op_locs.values())
                    .chain(mir.term_locs.values()).filter_map(|loc| position(*loc)).min()
                {
                    record(-1, first)?;
                }
                let mut calls = HashMap::new();
                for inst in mir.blocks.iter().flat_map(|b| &b.insts) {
                    if let MirInst::Call { target, dest, .. } = inst
                        && let Some(&callee) = targets.get(&target.0)
                    {
                        let loc = position(mir.op_loc(*dest));
                        calls.entry(callee).and_modify(|prior| {
                            if *prior != loc { *prior = None; }
                        }).or_insert(loc);
                    }
                }
                let mut calls: Vec<_> = calls.into_iter().collect();
                calls.sort_unstable_by_key(|(callee, _)| *callee);
                for (callee, loc) in calls {
                    if let Some(loc) = loc {
                        record(callee as i64, loc)?;
                    }
                }
            }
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
