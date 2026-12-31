//! Optional source path using Coil's own frontend, without creating an
//! ArchivedProgram or re-decoding compiler output.
use compiler::{Pipeline, native_mir};
use std::collections::HashMap;
use std::path::PathBuf;

// The same destination must drive both target:: queries and object emission.
// Format 35 archives, in contrast, already have their target gates resolved.
fn triple(target: &str) -> Result<&'static str, String> {
    match target {
        "x86_64" => Ok("x86_64-unknown-linux-gnu"),
        "aarch64" => Ok("aarch64-unknown-linux-gnu"),
        "riscv64" | "riscv64+v" => Ok("riscv64-unknown-linux-gnu"),
        "x86_64-macos" => Ok("x86_64-apple-darwin"),
        "aarch64-macos" => Ok("aarch64-apple-darwin"),
        "x86_64-windows" => Ok("x86_64-pc-windows-gnu"),
        _ => Err(format!("unknown architecture {target:?}")),
    }
}

pub fn compile(
    path: &str, target: &str, roots: Vec<PathBuf>, lines: bool, typed: bool, libc: bool,
    imports: &crate::typed::Imports,
) -> Result<(Vec<native_mir::NativeBody>, HashMap<String, u32>, common::ProgramDebug), String> {
    let mut pipeline = Pipeline::new();
    let mut grants = pipeline.host_grants().clone();
    grants.allow_libc = libc;
    if imports.memory {
        grants.allow_memory.push(String::new()); // --allow-memory for all source modules
    }
    grants.target = Some(triple(target)?.into());
    pipeline.set_host_grants(grants);
    pipeline.bind_project_root(std::env::current_dir().map_err(|e| e.to_string())?, roots);
    pipeline.set_call_fold(false);
    pipeline.set_auto_par(false);
    pipeline.set_runs_mir();
    native_mir::start_native_capture();
    if pipeline.compile_src_from_file(path).is_err() {
        let _ = pipeline.finish_reporting();
        return Err(format!("cannot compile {path:?}"));
    }
    let bodies = native_mir::take_native_capture();
    pipeline.finish_reporting().map_err(|e| e.to_string())?;
    if imports.managed() && pipeline.memory() != common::MemoryStrategy::Counting {
        return Err("handle hooks require reference-counted Coil MIR".into());
    }
    native_mir::archive::validate_memory_hooks(&bodies, pipeline.memory())?;
    // Avoid reading source files again unless the host requested lines.
    let mut debug = if lines {
        pipeline.program_debug_full()
    } else if typed {
        common::ProgramDebug::default()
    } else {
        common::ProgramDebug {
            inline_scopes: pipeline.compiler().inline_scopes(),
            fn_symbols: pipeline.compiler().fn_debug_symbols(),
            ..Default::default()
        }
    };
    // The typed protocol names calls by group index, not archive body ID.
    let symbols = std::mem::take(&mut debug.fn_symbols);
    let ids = symbols.into_iter().filter(|_| !typed)
        .map(|symbol| (symbol.name, symbol.body_id)).collect();
    Ok((bodies, ids, debug))
}
