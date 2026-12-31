//! Print assembly for a C caller of the raw package ABI, without Coil wrappers.
use compiler::native_mir::{NativeBody, archive};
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
    let ids = resolve(&bodies, &names)?;
    let mut leaves = armature_select::compile_package_functions(&bodies, &ids, arch, optimize)?;
    assert_eq!(leaves.len(), names.len());
    // Select the real multi-word MIR twins, not the tuple-allocating originals.
    let wide_ids = resolve(&bodies, &["abi_wide$words", "abi_wide_checked$words"])?;
    let wide = armature_select::compile_package_results(&bodies, &wide_ids, arch, optimize)?;
    assert_eq!(wide.len(), wide_ids.len());
    leaves.extend(wide);
    let names = names.into_iter().chain(["abi_wide", "abi_wide_checked"]);
    println!(".text");
    for (name, result) in names.zip(leaves) {
        let leaf = result.map_err(|e| format!("{name}: {e}"))?;
        match (name, leaf.sites.as_slice()) {
            ("abi_checked", [site]) => {
                fs::write(dir.join("site.txt"), format!("{}\n", site.0))
                    .map_err(|e| e.to_string())?;
            }
            ("abi_checked", _) => return Err("expected one checked addition".into()),
            ("abi_wide_checked", [add, sub]) => {
                assert_ne!(add, sub);
                println!(".pushsection .rodata");
                println!(".balign 8");
                println!(".globl abi_wide_sites");
                println!("abi_wide_sites: .quad {}, {}", add.0, sub.0);
                println!(".popsection");
            }
            ("abi_wide_checked", _) => return Err("expected checked addition and subtraction".into()),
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
    emit_group(&bodies, arch, optimize, dir)?;
    let ids = resolve(&bodies, &["checked_loop$words", "checked_leaf$words"])?;
    let group = armature_select::compile_unpolled_checked_package_group(&bodies, &ids, arch, optimize)?;
    write_group(group, &["checked_loop", "loop_leaf"], dir, "checked-loop.bin")?;
    println!(".section .note.GNU-stack,\"\",%progbits");
    Ok(())
}

fn resolve(bodies: &[NativeBody], names: &[&str]) -> Result<Vec<usize>, String> {
    names
        .iter()
        .map(|&name| {
            let mut matches = bodies.iter().enumerate().filter(|(_, b)| b.name == name);
            let (id, _) = matches.next().ok_or_else(|| format!("missing function {name}"))?;
            if matches.next().is_some() {
                return Err(format!("duplicate function {name}"));
            }
            Ok(id)
        })
        .collect()
}

fn emit_group(bodies: &[NativeBody], arch: &str, optimize: bool, dir: &Path) -> Result<(), String> {
    use armature_select::compile_package_group;

    // Deliberately differ from archive order, with a backward call to mix
    // and forward calls to test and delta.
    let names = ["group_mix", "group_run", "group_test", "group_delta"];
    let ids = resolve(bodies, &names)?;
    let group = compile_package_group(bodies, &ids, arch, optimize)?;
    assert!(compile_package_group(bodies, &ids[..3], arch, optimize).is_err());
    let mut duplicate = ids;
    duplicate.push(duplicate[0]);
    assert!(compile_package_group(bodies, &duplicate, arch, optimize).is_err());

    write_group(group, &names, dir, "group.bin")?;

    let ids = resolve(bodies, &[
        "result_packet$words", "result_run$words", "result_pair", "result_three$words",
    ])?;
    let names = ["result_packet", "result_run", "result_pair", "result_three"];
    let group = armature_select::compile_package_result_group(bodies, &ids, arch, optimize)?;
    write_group(group, &names, dir, "result-group.bin")?;
    emit_checked_group(bodies, arch, optimize, dir)
}

fn emit_checked_group(bodies: &[NativeBody], arch: &str, optimize: bool, dir: &Path)
    -> Result<(), String>
{
    use compiler::native_mir::{MirBinOp, MirInst};

    let ids = resolve(bodies, &[
        "checked_scale$words", "checked_run$words", "result_pair", "checked_leaf$words",
    ])?;
    let names = ["checked_scale", "checked_run", "checked_plain", "checked_leaf"];
    let group = armature_select::compile_checked_package_group(bodies, &ids, arch, optimize)?;
    // Supply the C oracle with the original destinations, independent of the
    // provider's status encoding and the order in which calls are lowered.
    println!(".pushsection .rodata");
    println!(".balign 8");
    println!(".globl checked_destinations");
    println!("checked_destinations:");
    for (index, expected) in [(3, MirBinOp::Add), (0, MirBinOp::Mul), (1, MirBinOp::Div)] {
        let mir = &bodies[ids[index]].mir;
        let mut outputs = mir.blocks.iter().flat_map(|b| &b.insts).filter_map(|inst| {
            match inst {
                MirInst::Bin { op, dest, .. } if *op == expected => Some(dest.0),
                _ => None,
            }
        });
        let dest = outputs.next().ok_or_else(|| format!("missing arithmetic in {}", names[index]))?;
        assert!(outputs.next().is_none());
        println!(".quad {dest}");
    }
    println!(".popsection");
    write_group(group, &names, dir, "checked-group.bin")
}

fn write_group(group: armature_select::PackageGroup, names: &[&str], dir: &Path, file: &str)
    -> Result<(), String>
{
    assert_eq!(group.offsets.len(), names.len());
    assert!(group.align.is_power_of_two());
    assert_eq!(group.stack_bytes.len(), names.len());
    let metadata: String = names.iter().enumerate()
        .map(|(i, name)| format!("{} {} {}\n", name, group.offsets[i], group.stack_bytes[i]))
        .collect();
    fs::write(dir.join(format!("{file}.stack")), metadata).map_err(|e| e.to_string())?;
    let mut entries: Vec<_> = group.offsets.into_iter().zip(names).collect();
    entries.sort_unstable();
    let file = dir.join(file);
    fs::write(&file, &group.bytes).map_err(|e| e.to_string())?;
    println!(".balign {}", group.align);
    // Keep every byte, including any prefix and padding, at its linked offset.
    if entries[0].0 != 0 {
        println!(".incbin {file:?}, 0, {}", entries[0].0);
    }
    for (i, &(start, name)) in entries.iter().enumerate() {
        let end = entries.get(i + 1).map_or(group.bytes.len(), |e| e.0);
        assert!(start < end && end <= group.bytes.len());
        println!(".globl {name}");
        println!(".type {name}, %function");
        println!("{name}:");
        println!(".incbin {file:?}, {start}, {}", end - start);
        println!(".size {name}, .-{name}");
    }
    Ok(())
}
