//! Exercise the library in a compiler process without an intermediate file.
mod bridge;
mod frontend;
mod locations;
mod selection;
mod typed;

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
        return Err("expected ARCHIVE.ccoil or --source [--root DIR] FILE.coil, then ROOTS TARGET [HANDLER] [--typed [--libm]] [--optimize] [--unwind-tables] [--debug-lines]".into());
    };
    let mut handler = "";
    let mut optimize = false;
    let mut tables = false;
    let mut lines = false;
    let mut typed = false;
    let mut libm = false;
    for (i, option) in options.iter().enumerate() {
        match option.as_str() {
            "--optimize" => optimize = true,
            "--unwind-tables" => tables = true,
            "--typed" => typed = true,
            "--libm" => libm = true,
            "--debug-lines" => lines = true,
            name if i == 0 && !name.starts_with("--") => handler = name,
            _ => return Err(format!("invalid option {option:?}")),
        }
    }
    if libm && !typed {
        return Err("--libm requires --typed in the in-process host".into());
    }
    let (bodies, ids, debug) = if source {
        frontend::compile(path, target, roots, lines, typed)?
    } else {
        let program = coil_cli::try_load_archive(path)
            .map_err(|e| format!("cannot read Coil archive {path:?}: {e:?}"))?;
        let (bodies, ids) = archive::decode_executable(&program.native_mir, program.memory)?;
        let debug = if lines {
            program.debug
        } else {
            common::ProgramDebug {
                inline_scopes: program.debug.inline_scopes,
                ..Default::default()
            }
        };
        (bodies, ids, debug)
    };
    let bodies = selection::select(bodies, names, Some(&HashSet::new()))?;
    let mut backend = bridge::Backend::new()?;
    let object = if typed {
        backend.compile_typed(&bodies, lines.then_some(&debug), target, handler, optimize, tables, libm)
            .map_err(|e| format!("typed handoff: {e}"))?
    } else if lines {
        backend.compile_debug(&bodies, &ids, &debug, target, handler, optimize, tables)?
    } else {
        backend.compile(&bodies, &ids, &debug.inline_scopes, target, handler, optimize, tables)?
    };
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
