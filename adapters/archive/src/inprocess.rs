//! Exercise the library in a compiler process without an intermediate file.
mod bridge;
mod cleanup;
mod frontend;
mod frozen;
mod table_reads;
mod externs;
mod locations;
mod raw;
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
        return Err("expected ARCHIVE.ccoil or --source [--root DIR] FILE.coil, then ROOTS TARGET [HANDLER] [--typed [--jobs N] [--freeze-statics | --freeze-tables PREFIX] [--libm] [--extern NAME SYMBOL SIG] [--callback FUNCTION INDEX SYMBOL SIG] [--function LABEL HANDLE SYMBOL SIG] [--capture LABEL SYMBOL SIG] [--capture-in FUNCTION SYMBOL SIG] [--capture-all-in FUNCTION SYMBOL SIG] [--factory FUNCTION SYMBOL SIG] [--allow-libc] [--allow-memory [--atomic-runtime]] [--retain-return SYMBOL] [--release SYMBOL [--cleanup-on-unwind]] [--array-len SYMBOL] [--array-read SYMBOL] [--try-row-len SYMBOL] [--try-row-read SYMBOL] [--array-borrow SYMBOL] [--array-write SYMBOL] [--array-replace SYMBOL] [--share-row SYMBOL | --try-share-row SYMBOL] [--keep-text SYMBOL | --try-keep-text SYMBOL] [--array-new SYMBOL]] [--optimize [--balance-switches] [--borrow-joins]] [--unwind-tables] [--debug-lines]".into());
    };
    let mut handler = "";
    let mut factories = false;
    let mut optimize = false;
    let mut tables = false;
    let mut lines = false;
    let mut typed = false;
    let mut freeze = false;
    let mut prefix = None;
    let mut jobs = 0u8;
    let mut imports = typed::Imports::default();
    let mut libc = false;
    let mut options = options.iter().enumerate();
    while let Some((i, option)) = options.next() {
        match option.as_str() {
            "--optimize" => optimize = true,
            "--borrow-joins" => imports.borrow_joins = true,
            "--balance-switches" => imports.balance_switches = true,
            "--unwind-tables" => tables = true,
            "--cleanup-on-unwind" => imports.cleanup_on_unwind = true,
            "--typed" => typed = true,
            "--freeze-statics" => freeze = true,
            "--freeze-tables" => {
                if prefix.is_some() { return Err("expected --freeze-tables once".into()); }
                let (_, name) = options.next().ok_or("expected --freeze-tables PREFIX")?;
                if name.is_empty() || name.starts_with(|c: char| c.is_ascii_digit())
                    || !name.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'_')
                {
                    return Err("expected a C identifier for the table prefix".into());
                }
                prefix = Some(name.as_str());
                freeze = true;
            }
            "--jobs" => {
                if jobs != 0 {
                    return Err("expected --jobs once".into());
                }
                jobs = options.next()
                    .and_then(|(_, n)| n.parse::<u8>().ok())
                    .filter(|&n| n != 0)
                    .ok_or("expected --jobs N with N in 1..=255")?;
            }
            "--allow-libc" => libc = true,
            "--allow-memory" => imports.memory = true,
            "--atomic-runtime" => imports.atomic_runtime = true,
            flag @ ("--retain-return" | "--release" | "--array-len" | "--array-read"
                | "--try-row-len" | "--try-row-read" | "--array-borrow" | "--array-write"
                | "--array-replace" | "--share-row" | "--try-share-row"
                | "--keep-text" | "--try-keep-text" | "--array-new") => {
                let (_, symbol) = options.next().ok_or_else(|| format!("expected {flag} SYMBOL"))?;
                imports.hook(flag, symbol)?;
            }
            flag @ ("--capture" | "--capture-in" | "--capture-all-in" | "--factory") => {
                let mut arg = || options.next().map(|(_, v)| v.as_str())
                    .ok_or_else(|| format!("expected {flag} TARGET SYMBOL SIG"));
                factories |= flag == "--factory";
                imports.capture(flag, arg()?, arg()?, arg()?)?;
            }
            "--function" => {
                let mut arg = || options.next().map(|(_, v)| v.as_str())
                    .ok_or("expected --function LABEL HANDLE SYMBOL SIG");
                imports.function(arg()?, arg()?, arg()?, arg()?)?;
            }
            "--callback" => {
                let mut arg = || options.next().map(|(_, v)| v.as_str())
                    .ok_or("expected --callback FUNCTION INDEX SYMBOL SIG");
                imports.callbacks.add(arg()?, arg()?, arg()?, arg()?)?;
            }
            "--extern" => {
                let mut arg = || options.next().map(|(_, v)| v.as_str())
                    .ok_or("expected --extern NAME SYMBOL SIG");
                imports.bindings.add(arg()?, arg()?, arg()?)?;
            }
            "--libm" => imports.libm = true,
            "--debug-lines" => lines = true,
            name if i == 0 && !name.starts_with("--") => handler = name,
            _ => return Err(format!("invalid option {option:?}")),
        }
    }
    if jobs != 0 && !typed {
        return Err("--jobs requires --typed".into());
    }
    if factories {
        if !typed { return Err("--factory requires --typed".into()); }
        if !imports.memory { return Err("--factory requires --allow-memory".into()); }
    }
    if imports.captures && !typed {
        return Err("--capture requires --typed".into());
    }
    if !imports.callbacks.is_empty() && !typed {
        return Err("--callback requires --typed".into());
    }
    if imports.atomic_runtime && !typed {
        return Err("--atomic-runtime requires --typed".into());
    }
    if imports.borrow_joins && !typed {
        return Err("--borrow-joins requires --typed".into());
    }
    if imports.balance_switches && !typed {
        return Err("--balance-switches requires --typed".into());
    }
    imports.check_cleanup(typed, tables, target)?;
    imports.check_options(optimize)?;
    if !typed && (!imports.bindings.is_empty() || libc || imports.memory || imports.managed()) {
        return Err("foreign and handle options require --typed in the in-process host".into());
    }
    if freeze && source {
        return Err("--freeze-statics or --freeze-tables requires a compiled .ccoil archive".into());
    }
    if freeze && !typed {
        return Err("--freeze-statics or --freeze-tables requires --typed".into());
    }
    if imports.libm && !typed {
        return Err("--libm requires --typed in the in-process host".into());
    }
    let (bodies, ids, debug) = if source {
        let (bodies, ids, debug) = frontend::compile(path, target, roots, lines, typed, libc, &imports)?;
        (selection::select(bodies, names, Some(&HashSet::new()))?, ids, debug)
    } else {
        let program = coil_cli::try_load_archive(path)
            .map_err(|e| format!("cannot read Coil archive {path:?}: {e:?}"))?;
        if imports.managed() && program.memory != common::MemoryStrategy::Counting {
            return Err("handle hooks require reference-counted Coil MIR".into());
        }
        let (bodies, ids) = archive::decode_executable(&program.native_mir, program.memory)?;
        let bodies = if freeze {
            frozen::select(bodies, names, &program, prefix, &mut imports.tables)?
        } else {
            selection::select(bodies, names, Some(&HashSet::new()))?
        };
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
    let mut backend = bridge::Backend::new()?;
    let object = if typed {
        backend.compile_typed(&bodies, lines.then_some(&debug), target, handler, optimize, tables, jobs, &imports)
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
