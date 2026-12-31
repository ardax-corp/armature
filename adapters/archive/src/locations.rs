//! Source coordinates for both archive and in-memory consumers.
//! Positions refer to selected body indices and original MIR results.
use compiler::native_mir::{MirBinOp, MirInst, MirTy, NativeBody};
use std::io::Write;

pub fn write(
    rows: &mut impl Write, selected: &[NativeBody], debug: &common::ProgramDebug,
) -> Result<(), String> {
    write_mapped(rows, selected, debug, false, |_, dest| Ok(dest.0 as i64))
}

pub fn write_mapped(
    rows: &mut impl Write, selected: &[NativeBody], debug: &common::ProgramDebug,
    checked: bool,
    key: impl Fn(usize, compiler::native_mir::ValueId) -> Result<i64, String>,
) -> Result<(), String> {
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
        for inst in mir.blocks.iter().flat_map(|b| &b.insts) {
            let dest = match inst {
                // In the typed subset these are validated loader reads,
                // removed together with the corresponding release sequence.
                MirInst::LoadStatic { .. } if checked => continue,
                MirInst::Bin {
                    dest, ty: MirTy::I64,
                    op: MirBinOp::Add | MirBinOp::Sub | MirBinOp::Mul | MirBinOp::Div
                        | MirBinOp::Pow | MirBinOp::Rem | MirBinOp::Shl | MirBinOp::Shr, ..
                } if checked => *dest,
                MirInst::Unary { dest, op: compiler::native_mir::MirUnaryOp::Neg, .. }
                    if checked && mir.ty(*dest) == MirTy::I64 => *dest,
                MirInst::Bin {
                    dest, ty: MirTy::F64, op: MirBinOp::Pow | MirBinOp::Rem, ..
                }
                | MirInst::Call { dest, .. }
                | MirInst::CallIndirect { dest, .. }
                | MirInst::ExternCall { dest, .. }
                | MirInst::LoadStatic { dest, .. }
                | MirInst::StoreStatic { dest, .. }
                | MirInst::HostInvoke { dest, .. } => *dest,
                _ => continue,
            };
            if let Some(loc) = position(mir.op_loc(dest)) {
                record(key(id, dest)?, loc)?;
            }
        }
    }
    Ok(())
}
