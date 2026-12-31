//! Print assembly for a C caller of the raw package ABI, without Coil wrappers.
use compiler::native_mir::archive;
use std::{env, fs, path::Path};

fn main() -> Result<(), String> {
    let args: Vec<_> = env::args().collect();
    let [_, arch, out, path, mode] = args.as_slice() else {
        return Err("expected ARCH OUTDIR ARCHIVE.ccoil plain|optimized".into());
    };
    let optimize = match mode.as_str() {
        "plain" => false,
        "optimized" => true,
        _ => return Err("expected plain or optimized".into()),
    };
    let dir = Path::new(out);
    fs::create_dir_all(dir).map_err(|e| e.to_string())?;
    let program = coil_cli::try_load_archive(path)
        .map_err(|e| format!("cannot read Coil archive {path:?}: {e:?}"))?;
    let (bodies, _) = archive::decode_executable(&program.native_mir, program.memory)?;
    let names = ["abi_checked", "abi_plain", "abi_bool", "abi_float"];
    let ids = names
        .iter()
        .map(|&name| {
            bodies
                .iter()
                .position(|body| body.name == name)
                .ok_or_else(|| format!("missing function {name}"))
        })
        .collect::<Result<Vec<_>, _>>()?;
    let leaves = armature_select::compile_package_functions(&bodies, &ids, arch, optimize)?;
    assert_eq!(leaves.len(), names.len());
    println!(".text");
    for (name, result) in names.into_iter().zip(leaves) {
        let leaf = result.map_err(|e| format!("{name}: {e}"))?;
        match (name, leaf.sites.as_slice()) {
            ("abi_checked", [site]) => {
                fs::write(dir.join("site.txt"), format!("{}\n", site.0))
                    .map_err(|e| e.to_string())?;
            }
            ("abi_checked", _) => return Err("expected one checked addition".into()),
            (_, []) => {}
            _ => return Err(format!("unexpected status return from {name}")),
        }
        let file = dir.join(format!("{name}.bin"));
        fs::write(&file, leaf.code.bytes).map_err(|e| e.to_string())?;
        println!(".balign {}", leaf.code.align);
        println!(".globl {name}");
        println!(".type {name}, %function");
        println!("{name}:");
        println!(".incbin {file:?}");
        println!(".size {name}, .-{name}");
    }
    println!(".section .note.GNU-stack,\"\",%progbits");
    Ok(())
}
