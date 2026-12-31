//! Source coordinates for both archive and in-memory consumers.
//! Positions refer to selected body indices and original MIR results.
use compiler::native_mir::{MirBinOp, MirInst, MirTy, NativeBody};
use std::io::Write;

pub fn write(
    rows: &mut impl Write, selected: &[NativeBody], debug: &common::ProgramDebug,
) -> Result<(), String> {
    write_mapped(rows, selected, debug, false, &[], |_, dest| Ok([dest.0 as i64]))
}

pub fn write_mapped<I: IntoIterator<Item = i64>>(
    rows: &mut impl Write, selected: &[NativeBody], debug: &common::ProgramDebug,
    checked: bool, dispatch_sites: &[(usize, usize, i64)],
    key: impl Fn(usize, compiler::native_mir::ValueId) -> Result<I, String>,
) -> Result<(), String> {
    let mut anchors = Vec::new();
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
        let entry = mir.value_locs.values().chain(mir.op_locs.values())
            .chain(mir.term_locs.values()).filter_map(|loc| position(*loc)).min();
        if !dispatch_sites.is_empty() { anchors.push(entry); }
        if let Some(first) = entry {
            record(-1, first)?;
        }
        for (block, insts, offset) in mir.blocks.iter().flat_map(|b| {
            (0..b.insts.len()).map(move |i| (b.id, &b.insts, i))
        }) {
            let inst = &insts[offset];
            let dest = match inst {
                // In the typed subset these are validated loader reads,
                // removed together with the corresponding release sequence.
                MirInst::LoadStatic { .. } if checked => continue,
                // Pure numeric hosts become inline instructions. They have
                // no call or trap site, even when adjacent arithmetic checks.
                MirInst::HostInvoke {
                    native_id: common::NUM_SQRT_ID | common::NUM_WRAPPING_ADD_ID
                        | common::NUM_WRAPPING_SUB_ID | common::NUM_WRAPPING_MUL_ID
                        | common::NUM_WRAPPING_NEG_ID | common::NUM_MUL_FITS_ID
                        | common::FFI_F32_BITS_ID | common::FFI_F32_FROM_BITS_ID, ..
                } if checked => continue,
                // Inlined memory accesses have no call or trap site.
                MirInst::HostInvoke { native_id: common::MEM_LOAD8_ID..=common::MEM_STORE64_ID | common::MEM_COPY_ID, .. }
                    if checked => continue,
                MirInst::Index { dest, .. } | MirInst::StoreIndex { dest, .. }
                | MirInst::ArrayLen { dest, .. }
                | MirInst::Alloc { dest, .. } if checked => *dest,
                // The constructor hook already returns an owner.
                MirInst::RcInc { .. } if checked && offset > 0
                    && matches!(insts[offset - 1], MirInst::Alloc { .. }) => continue,
                MirInst::RcInc { dest, src, .. } | MirInst::RcDec { dest, src, .. }
                    if checked && mir.ty(*src) == MirTy::HeapRef => *dest,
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
            // Counting inserts retain/release nodes after source mapping.
            // Attribute these to the exit they implement, then the entry.
            let origin = position(mir.op_loc(dest)).or_else(|| match inst {
                MirInst::HostInvoke { native_id: common::STRING_KEEP_ID, .. } if checked => entry,
                MirInst::RcInc { .. } | MirInst::RcDec { .. } => position(mir.term_loc(block)).or(entry),
                _ => None,
            });
            if let Some(loc) = origin {
                for target in key(id, dest)? { record(target, loc)?; }
            }
        }
    }
    // A generated dispatcher has no source body. Attribute each outgoing
    // call to the same entry anchor as its selected lambda.
    for &(dispatcher, target, site) in dispatch_sites {
        if let Some((path, line, col)) = anchors[target] {
            writeln!(rows, "{dispatcher}\t{site}\t{line}\t{col}\t{path}").map_err(|e| e.to_string())?;
        }
    }
    Ok(())
}
