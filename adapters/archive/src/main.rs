//! Optional host tooling for trusted .ccoil files. Coil owns archive validation
//! and serialization. Armature's Coil adapter owns all instruction lowering.
use compiler::native_mir::{NativeBody, archive};
use std::collections::HashMap;
use std::env;
use std::io::{self, Write};
use std::process::ExitCode;

fn select(bodies: Vec<NativeBody>, names: &str) -> Result<Vec<NativeBody>, String> {
    let mut order = HashMap::new();
    for (index, name) in names.split(',').enumerate() {
        if name.is_empty() || order.insert(name, index).is_some() {
            return Err(format!("empty or repeated function name {name:?}"));
        }
    }
    let mut selected: Vec<Option<NativeBody>> = (0..order.len()).map(|_| None).collect();
    for body in bodies {
        if let Some(&slot) = order.get(body.name.as_str()) {
            if selected[slot].is_some() {
                return Err(format!("ambiguous function {:?}", body.name));
            }
            selected[slot] = Some(body);
        }
    }
    names
        .split(',')
        .zip(selected)
        .map(|(name, body)| body.ok_or_else(|| format!("missing function {name:?}")))
        .collect()
}

fn run() -> Result<(), String> {
    let args: Vec<_> = env::args().skip(1).collect();
    let [path, selection] = args.as_slice() else {
        return Err("usage: armature-select ARCHIVE.ccoil NAME[,NAME...]|--list".into());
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
        let selected = select(bodies, selection)?;
        let section = archive::encode(&selected, &ids, &scopes);
        out.write_all(&section).map_err(|e| e.to_string())?;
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
