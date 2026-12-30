//! Exercise the library in a compiler process without an intermediate file.
mod bridge;
mod frontend;
mod selection;

use compiler::native_mir::archive;
use std::collections::HashSet;
use std::io::Write;
use std::process::ExitCode;

fn run() -> Result<(), String> {
    let args: Vec<_> = std::env::args().skip(1).collect();
    let mut args = args.as_slice();
    let source = args.first().is_some_and(|s| s == "--source");
    let mut roots = Vec::new();
    if source {
        args = &args[1..];
        while let [flag, dir, rest @ ..] = args {
            if flag != "--root" {
                break;
            }
            roots.push(dir.into());
            args = rest;
        }
    }
    let [path, names, target, options @ ..] = args else {
        return Err("expected ARCHIVE.ccoil or --source [--root DIR] FILE.coil, then ROOTS TARGET [HANDLER] [--optimize] [--unwind-tables]".into());
    };
    let mut handler = "";
    let mut optimize = false;
    let mut tables = false;
    for (i, option) in options.iter().enumerate() {
        match option.as_str() {
            "--optimize" => optimize = true,
            "--unwind-tables" => tables = true,
            name if i == 0 && !name.starts_with("--") => handler = name,
            _ => return Err(format!("invalid option {option:?}")),
        }
    }
    let (bodies, ids, scopes) = if source {
        frontend::compile(path, target, roots)?
    } else {
        let program = coil_cli::try_load_archive(path)
            .map_err(|e| format!("cannot read Coil archive {path:?}: {e:?}"))?;
        let (bodies, ids) = archive::decode_executable(&program.native_mir, program.memory)?;
        (bodies, ids, program.debug.inline_scopes)
    };
    let bodies = selection::select(bodies, names, Some(&HashSet::new()))?;
    let mut backend = bridge::Backend::new()?;
    let object = backend.compile(&bodies, &ids, &scopes, target, handler, optimize, tables)?;
    std::io::stdout().lock().write_all(&object).map_err(|e| e.to_string())
}

fn main() -> ExitCode {
    match run() {
        Ok(()) => ExitCode::SUCCESS,
        Err(message) => {
            eprintln!("armature-inprocess: {message}");
            ExitCode::FAILURE
        }
    }
}
