//! Translate a closed scalar subset of Coil MIR to the public typed 1.11
//! protocol. No archive encoding, target registers or stack offsets here.
use compiler::native_mir::{
    BlockId, MirBinOp as Bin, MirCastKind as Cast, MirCmpOp as Cmp, MirConst, MirFunc,
    MirInst as Inst, MirTy as Ty, MirUnaryOp, NativeBody, Terminator, ValueId,
};
use std::collections::{BTreeSet, HashMap};

// Wire tags from adapters/typed.h, independent of the compiler's enum layout.
const CHECKED: i64 = 99;
const CONST: i64 = 1;
const CALL: i64 = 2;
const PROMOTE: i64 = 3;
const DEMOTE: i64 = 4;
const TO_BOOL: i64 = 71;
const RETURN: i64 = 1;
const JUMP: i64 = 2;
const BRANCH: i64 = 3;

fn scalar(ty: Ty) -> Result<i64, String> {
    match ty {
        Ty::Bool => Ok(1),
        Ty::I64 => Ok(3),
        Ty::F64 => Ok(5),
        _ => Err(format!("unsupported scalar type {ty:?}")),
    }
}

fn compare(ty: Ty, op: Cmp) -> Result<i64, String> {
    use Cmp::*;
    Ok(match (ty, op) {
        (Ty::I64 | Ty::Bool, Eq) => 23,
        (Ty::I64 | Ty::Bool, Ne) => 28,
        (Ty::I64, Lt) => 24,
        (Ty::I64, ULt) => 29,
        (Ty::I64, Le) => 30,
        (Ty::I64, ULe) => 31,
        (Ty::I64, Gt) => 32,
        (Ty::I64, UGt) => 33,
        (Ty::I64, Ge) => 34,
        (Ty::I64, UGe) => 35,
        (Ty::F64, Eq) => 14,
        (Ty::F64, Lt) => 15,
        (Ty::F64, Ne) => 47,
        (Ty::F64, Le) => 48,
        (Ty::F64, Gt) => 49,
        (Ty::F64, Ge) => 50,
        _ => return Err(format!("unsupported comparison {ty:?} {op:?}")),
    })
}

// Phi operands are read in their predecessor. Propagate other cross-block
// uses backwards only as far as the defining block. Sorted live-ins make
// the argument order independent of the worklist and hash table seeds.
fn live_ins(f: &MirFunc) -> Result<Vec<BTreeSet<ValueId>>, String> {
    let mut defs = vec![None; f.types.len()];
    let mut live = vec![BTreeSet::new(); f.blocks.len()];
    let preds = f.preds();
    let mut work = Vec::new();
    for &v in &f.params {
        defs[v.index()] = Some(f.entry);
    }
    for block in &f.blocks {
        for inst in &block.insts {
            defs[inst.dest().index()] = Some(block.id);
        }
    }
    for block in &f.blocks {
        // Most operands are local. Never put them on the worklist.
        let mut require = |at: BlockId, v: ValueId| {
            if defs[v.index()] != Some(at) {
                work.push((at, v));
            }
        };
        for inst in &block.insts {
            if let Inst::Phi { args, .. } = inst {
                if block.id == f.entry {
                    return Err("unsupported entry phi".into());
                }
                for &(pred, value) in args {
                    require(pred, value);
                }
            } else {
                for v in inst.operands() {
                    require(block.id, v);
                }
            }
        }
        let term = block.term.as_ref().ok_or("missing terminator")?;
        for v in term.uses() {
            require(block.id, v);
        }
    }
    while let Some((at, v)) = work.pop() {
        let def = defs[v.index()].ok_or_else(|| format!("missing definition of {v}"))?;
        if def != at && live[at.index()].insert(v) {
            if live[at.index()].len() > 256 || at == f.entry {
                return Err(format!("cannot forward {v} through {at}"));
            }
            work.extend(preds[at.index()].iter().map(|&p| (p, v)));
        }
    }
    Ok(live)
}

pub struct Group {
    pub words: Vec<i64>,
    pub sites: HashMap<(usize, ValueId), i64>,
}

impl Group {
    pub fn encode(bodies: &[NativeBody], lines: bool, report: bool) -> Result<Self, String> {
        let mut group = Self {
            words: vec![0x41524d54, 1, 11, 1 | 2 | 1024, 0, bodies.len() as i64, report as i64],
            sites: HashMap::new(),
        };
        let mut labels = HashMap::new();
        for (i, body) in bodies.iter().enumerate() {
            if let Some(label) = body.entry {
                labels.insert(label.0, i as i64);
            }
            let f = &body.mir;
            if f.entry.index() != 0 || f.ret_hi_ty.is_some() || !f.ret_more_tys.is_empty()
                || f.cleanup.is_some() || f.opaque_words || !f.homes.is_empty()
                || f.wait_owners.is_some() || f.emit_refusal.is_some()
            {
                return Err(format!("{}: expected a standalone scalar body", body.name));
            }
            f.verify().map_err(|e| format!("{}: {e}", body.name))?;
            let result = f.ret_ty.ok_or_else(|| format!("{}: missing scalar result", body.name))?;
            let tag = |ty| scalar(ty).map_err(|e| format!("{}: {e}", body.name));
            group.words.extend([tag(result)?, f.params.len() as i64]);
            for &v in &f.params {
                group.words.push(tag(f.ty(v))?);
            }
        }
        let reporter = if report {
            group.words.extend([3, 2, 3, 3]); // I64 (I64 reason, I64 site)
            bodies.len() as i64
        } else {
            -1
        };
        for (i, body) in bodies.iter().enumerate() {
            group.body(&body.mir, i, &labels, lines, reporter).map_err(|e| format!("{}: {e}", body.name))?;
        }
        Ok(group)
    }

    fn body(
        &mut self, f: &MirFunc, index: usize, labels: &HashMap<u32, i64>, lines: bool, reporter: i64,
    ) -> Result<(), String> {
        let live = live_ins(f)?;
        let out = &mut self.words;
        out.push(f.blocks.len() as i64);
        let mut ids = HashMap::new();
        for b in &f.blocks {
            ids.clear();
            if b.id == f.entry {
                for &v in &f.params {
                    ids.insert(v, ids.len() as i64);
                }
            } else {
                let start = out.len();
                out.push(0);
                let phis = b.insts.iter().filter_map(|inst| match inst {
                    Inst::Phi { dest, .. } => Some(*dest),
                    _ => None,
                });
                for v in phis.chain(live[b.id.index()].iter().copied()) {
                    ids.insert(v, ids.len() as i64);
                    out.push(scalar(f.ty(v))?);
                }
                out[start] = ids.len() as i64;
            }
            let base = ids.len() as i64;
            let mut next = base;
            let count = out.len();
            out.push(0);
            for inst in &b.insts {
                let id = |v: &ValueId| ids.get(v).copied()
                    .ok_or_else(|| format!("missing {v} in {}", b.id));
                let dest = inst.dest();
                let ty = scalar(f.ty(dest))?;
                match inst {
                    Inst::Phi { .. } => continue,
                    Inst::Const { c, .. } => {
                        let bits = match c {
                            MirConst::I64(n) => *n,
                            MirConst::F64(bits) => *bits as i64,
                            MirConst::Bool(flag) => i64::from(*flag),
                        };
                        out.extend([CONST, ty, bits]);
                    }
                    Inst::Bin { op, ty, lhs, rhs, .. } => {
                        // Only the explicit checked record carries Coil panic semantics.
                        let checked = match (ty, op) {
                            (Ty::I64, Bin::Add) => Some(20),
                            (Ty::I64, Bin::Sub) => Some(21),
                            (Ty::I64, Bin::Mul) => Some(22),
                            (Ty::I64, Bin::Shl) => Some(36),
                            (Ty::I64, Bin::Shr) => Some(37),
                            (Ty::I64, Bin::Div) => Some(41),
                            (Ty::I64, Bin::Rem) => Some(43),
                            _ => None,
                        };
                        if let Some(tag) = checked {
                            if lines {
                                self.sites.insert((index, dest), out.len() as i64);
                            }
                            out.extend([CHECKED, tag, id(lhs)?, id(rhs)?, dest.0 as i64, reporter]);
                        } else {
                            let tag = match (ty, op) {
                                (Ty::F64, Bin::Add) => 10,
                                (Ty::F64, Bin::Sub) => 11,
                                (Ty::F64, Bin::Mul) => 12,
                                (Ty::F64, Bin::Div) => 13,
                                (Ty::I64, Bin::BitAnd) => 25,
                                (Ty::I64, Bin::BitOr) => 26,
                                (Ty::I64, Bin::Xor) => 27,
                                _ => return Err(format!("unsupported {ty:?} {op:?} at {dest}")),
                            };
                            out.extend([tag, id(lhs)?, id(rhs)?]);
                        }
                    }
                    Inst::Cmp { op, ty, lhs, rhs, .. } => {
                        out.extend([compare(*ty, *op)?, id(lhs)?, id(rhs)?]);
                        // Integer comparisons in the wire format produce I32.
                        if *ty != Ty::F64 {
                            out.extend([TO_BOOL, next]);
                            next += 1;
                        }
                    }
                    Inst::Cast { kind: Cast::RoundF32, src, .. } => {
                        out.extend([DEMOTE, id(src)?, PROMOTE, next]);
                        next += 1;
                    }
                    Inst::Cast { kind: Cast::IntToFloat, src, .. } if f.ty(*src) == Ty::I64 => {
                        out.extend([76, id(src)?]);
                    }
                    Inst::Unary { op: MirUnaryOp::Neg, src, .. } if f.ty(*src) == Ty::I64 => {
                        out.extend([CONST, 3, 0]);
                        if lines {
                            self.sites.insert((index, dest), out.len() as i64);
                        }
                        out.extend([CHECKED, 21, next, id(src)?, dest.0 as i64, reporter]);
                        next += 1;
                    }
                    Inst::Unary { op: MirUnaryOp::Neg, src, .. } if f.ty(*src) == Ty::F64 => {
                        out.extend([65, id(src)?]);
                    }
                    Inst::Call { target, args, dest_hi: None, dest_more, .. } if dest_more.is_empty() => {
                        let callee = labels.get(&target.0).ok_or("missing call target")?;
                        if lines {
                            self.sites.insert((index, dest), out.len() as i64);
                        }
                        out.extend([CALL, *callee, args.len() as i64]);
                        for v in args {
                            out.push(id(v)?);
                        }
                    }
                    _ => return Err(format!("unsupported instruction in {}: {inst:?}", b.id)),
                }
                ids.insert(dest, next);
                next += 1;
            }
            out[count] = next - base;
            let id = |v: &ValueId| ids.get(v).copied()
                .ok_or_else(|| format!("missing outgoing {v} in {}", b.id));
            let edge = |out: &mut Vec<i64>, to: BlockId| -> Result<(), String> {
                if to == f.entry {
                    return Err("unsupported jump to function entry".into());
                }
                let start = out.len();
                out.extend([to.0 as i64, 0]);
                // MIR verification requires phis to form a prefix.
                for inst in &f.block(to).insts {
                    let Inst::Phi { args, .. } = inst else { break };
                    let (_, v) = args.iter().find(|(from, _)| *from == b.id)
                        .ok_or("missing phi input")?;
                    out.push(id(v)?);
                }
                for v in &live[to.index()] {
                    out.push(id(v)?);
                }
                out[start + 1] = (out.len() - start - 2) as i64;
                Ok(())
            };
            match b.term.as_ref().ok_or("missing terminator")? {
                Terminator::Return { lo: Some(v), hi: None, more } if more.is_empty() => {
                    out.extend([RETURN, id(v)?]);
                }
                Terminator::Jump { dest } => {
                    out.push(JUMP);
                    edge(out, *dest)?;
                }
                Terminator::Br { cond, taken, not_taken } => {
                    out.extend([BRANCH, id(cond)?]);
                    edge(out, *taken)?;
                    edge(out, *not_taken)?;
                }
                other => return Err(format!("unsupported terminator {other:?}")),
            }
        }
        Ok(())
    }
}
