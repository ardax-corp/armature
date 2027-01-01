//! Measure provider coverage without linking or executing any archive code.
//! The mixed compiler additionally checks runtime, ABI and polling obligations.
use std::collections::BTreeMap;
use std::io::Write;

fn main() -> Result<(), String> {
    let args: Vec<_> = std::env::args().skip(1).collect();
    let [path, arch, exports @ ..] = args.as_slice() else {
        return Err("expected ARCHIVE.ccoil TARGET [TAG_FUNCTION ...]".into());
    };
    let mut found = vec![false; exports.len()];
    let mut asm = std::io::BufWriter::new(std::io::stdout().lock());
    if !exports.is_empty() {
        writeln!(asm, ".section .note.GNU-stack,\"\",@progbits\n.text").map_err(|e| e.to_string())?;
    }
    let program = coil_cli::try_load_archive(path)
        .map_err(|e| format!("cannot read Coil archive {path:?}: {e:?}"))?;
    let (bodies, _) = compiler::native_mir::archive::decode_executable(&program.native_mir, program.memory)?;
    drop(program);
    let mut refusals = BTreeMap::new();
    let (mut complete, mut tails, mut tags, mut bytes) = (0, 0, 0, 0);
    // Keep only the current chunk's machine code and site maps.
    for start in (0..bodies.len()).step_by(512) {
        let ids: Vec<_> = (start..(start + 512).min(bodies.len())).collect();
        let results = armature_select::compile_projected_bodies(&bodies, &ids, arch, true)?;
        for (i, result) in ids.into_iter().zip(results) {
            match result {
                Ok(selected) => {
                    bytes += selected.leaf.code.bytes.len();
                    if selected.inputs.is_some() { tails += 1; }
                    else if selected.enum_tag.is_some() {
                        let name = &bodies[i].name;
                        eprintln!("enum tag\t{name}");
                        if let Some(j) = exports.iter().position(|s| s == name) {
                            if found[j] || !selected.leaf.sites.is_empty() {
                                return Err(format!("ambiguous or checked projection {name}"));
                            }
                            found[j] = true;
                            let code = selected.leaf.code;
                            writeln!(asm, ".balign {}\n.globl tag_{j}\ntag_{j}:", code.align)
                                .map_err(|e| e.to_string())?;
                            for byte in code.bytes {
                                writeln!(asm, ".byte {byte}").map_err(|e| e.to_string())?;
                            }
                        }
                        tags += 1;
                    }
                    else { complete += 1; }
                }
                Err(reason) => *refusals.entry(reason).or_insert(0usize) += 1,
            }
        }
    }
    eprintln!("{arch} {} bodies, {complete} scalar implementations, {tails} continuations, {tags} enum projections, {bytes} code bytes", bodies.len());
    let mut reasons: Vec<_> = refusals.into_iter().collect();
    reasons.sort_by_key(|(_, count)| std::cmp::Reverse(*count));
    for (reason, count) in reasons { eprintln!("{count}\t{reason}"); }
    if let Some(j) = found.iter().position(|ok| !ok) {
        return Err(format!("missing enum projection {}", exports[j]));
    }
    asm.flush().map_err(|e| e.to_string())
}
