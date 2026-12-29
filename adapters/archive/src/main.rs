//! Optional host tooling for trusted .ccoil files. Coil owns archive validation
//! and serialization. Armature's Coil adapter owns all instruction lowering.
use compiler::native_mir::{MirAllocKind, MirInst, NativeBody, archive};
use std::collections::{HashMap, HashSet};
use std::env;
use std::io::{self, Write};
use std::process::ExitCode;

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
    let (path, selection, closure) = match args.as_slice() {
        [path, names] => (path, names, None),
        [path, flag, names, file, labels @ ..] if flag == "--closure" && names != "--list" => {
            let imports = labels.iter().map(|value| {
                value.parse::<u32>().map_err(|_| format!("invalid import label {value:?}"))
            }).collect::<Result<HashSet<_>, _>>()?;
            (path, names, Some((file, imports)))
        }
        _ => return Err("expected ARCHIVE.ccoil and names, --list or --closure NAMES FILE [LABEL...]".into()),
    };
    // Release the outer archive before decoding all MIR instructions.
    let (section, memory, scopes) = {
        let program = coil_cli::try_load_archive(path).map_err(|why| match why {
            coil_cli::LoadErr::Version(version) => format!(
                "unsupported archive {}.{}. Rebuild the selector with matching Coil sources",
                version >> 16,
                version & 0xffff
            ),
            other => format!("cannot read Coil archive {path:?}: {other:?}"),
        })?;
        (program.native_mir, program.memory, program.debug.inline_scopes)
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
        let selected = select(bodies, selection, closure.as_ref().map(|(_, ids)| ids))?;
        let section = archive::encode(&selected, &ids, &scopes);
        if let Some((file, _)) = closure {
            std::fs::File::create_new(file)
                .and_then(|mut f| f.write_all(&section))
                .map_err(|e| e.to_string())?;
            for (i, body) in selected.iter().enumerate() {
                write!(out, "{}{}", if i == 0 { "" } else { "," }, body.name)
                    .map_err(|e| e.to_string())?;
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
