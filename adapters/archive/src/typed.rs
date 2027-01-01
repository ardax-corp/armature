//! Translate scalar Coil MIR and multiword results to the public typed 1.34
//! protocol. No archive encoding, target registers or stack offsets here.
use crate::cleanup::{OwnedRead, ReadIndex, Replacement};
use crate::externs::{Bindings, loader_values};
use compiler::native_mir::{
    BlockId, MirAllocKind, MirBinOp as Bin, MirCastKind as Cast, MirCmpOp as Cmp, MirConst, MirFunc,
    MirInst as Inst, MirTy as Ty, MirUnaryOp, NativeBody, Terminator, ValueId,
};
use std::collections::{BTreeSet, HashMap};

#[path = "numeric.rs"]
mod numeric;
#[path = "row_failure.rs"]
mod row_failure;
#[path = "live_edges.rs"]
mod live_edges;
#[path = "live_graph.rs"]
mod live_graph;
#[path = "live_guard.rs"]
mod live_guard;
#[path = "live_calls.rs"]
pub(crate) mod live_calls;
#[path = "callbacks.rs"]
mod callbacks;
#[path = "factory.rs"]
mod factory;
#[path = "named.rs"]
mod named;
#[path = "environments.rs"]
mod environments;
#[path = "local_capture.rs"]
mod local_capture;
#[path = "carried.rs"]
mod carried;
#[path = "carried_cleanup.rs"]
mod carried_cleanup;
#[path = "switches.rs"]
mod switches;

// Wire tags from interface/typed.h, independent of the compiler's enum layout.
const FEATURE_PROPAGATE: i64 = 268435456;
const FEATURE_TABLES: i64 = 1 << 32;
const TABLE: i64 = 115;
const PROPAGATE: i64 = 114;
const FEATURE_GUARD_STATUS: i64 = 134217728;
const FEATURE_PAIRS: i64 = 4;
const PAIR: i64 = 7;
const MAKE_PAIR: i64 = 6;
const FIELD: i64 = 7;
const SELECT: i64 = 8;
const FEATURE_SELECT: i64 = 33554432;
const CHECKED: i64 = 99;
const IPOW: i64 = 100;
const FEATURE_POWER: i64 = 2048;
const BOUNDS: i64 = 101;
const FEATURE_BOUNDS: i64 = 4096;
const FEATURE_PROJECTIONS: i64 = 8192;
pub(crate) const CONST: i64 = 1;
pub(crate) const CALL: i64 = 2;
pub(crate) const PROMOTE: i64 = 3;
pub(crate) const DEMOTE: i64 = 4;
const NOT: i64 = 64;
pub(crate) const ZEXT: i64 = 70;
pub(crate) const TO_BOOL: i64 = 71;
const BOOL_I32: i64 = 72;
const BITCAST: i64 = 73;
const SAT_I64: i64 = 80;
const RETURN: i64 = 1;
const JUMP: i64 = 2;
const BRANCH: i64 = 3;
const TRAP: i64 = 4;
const CHECK_OWNER: i64 = 6;
const TRY_OWNER: i64 = 10;
const ON_SUCCESS: i64 = 11;
const SLOT: i64 = 98;
const LOAD: i64 = 90;
pub(crate) const STORE: i64 = 91;
pub(crate) const FEATURE_MEMORY: i64 = 32;
const FEATURE_MOVE: i64 = 524288;
const FEATURE_SWITCH: i64 = 1048576;
const FEATURE_CLEANUP: i64 = 2097152;
const SWITCH: i64 = 8;
const FEATURE_SLOTS: i64 = 64;
const FEATURE_TRY_OWNER: i64 = 256;

fn scalar(ty: Ty) -> Result<i64, String> {
    match ty {
        Ty::Bool => Ok(1),
        Ty::I64 => Ok(3),
        Ty::F64 => Ok(5),
        _ => Err(format!("unsupported scalar type {ty:?}")),
    }
}

// Boolean fields of a two-word Coil result occupy a whole word. Retain
// the original types in the call table so I64 cannot stand in for Bool.
fn pair_tag(ty: Ty) -> Result<i64, String> {
    match ty {
        Ty::Bool | Ty::I64 => Ok(3),
        Ty::F64 => Ok(5),
        _ => Err(format!("unsupported pair field {ty:?}")),
    }
}

struct Callee {
    index: i64,
    result: Ty,
    high: Option<Ty>,
    option_tag: bool,
}

// A numeric option may release its second word. The only raw words
// we can discard safely are proven literal tags, never arbitrary I64s.
fn literal_tags(f: &MirFunc) -> bool {
    if f.ret_hi_ty != Some(Ty::I64) { return false; }
    let mut found = false;
    for block in &f.blocks {
        if let Some(Terminator::Return { hi, .. }) = &block.term {
            let Some(tag) = hi else { return false };
            if !block.insts.iter().any(|inst| matches!(inst,
                Inst::Const { dest, c: MirConst::I64(0 | 1) } if dest == tag))
            {
                return false;
            }
            found = true;
        }
    }
    found
}

// Inline scalar operations that cannot call out or trigger a Coil panic.
// The live-owner proof uses the same tags and signatures as emission.
fn inline_binary(ty: Ty, op: Bin) -> Option<i64> {
    Some(match (ty, op) {
        (Ty::F64, Bin::Add) => 10,
        (Ty::F64, Bin::Sub) => 11,
        (Ty::F64, Bin::Mul) => 12,
        (Ty::F64, Bin::Div) => 13,
        (Ty::I64 | Ty::Bool, Bin::BitAnd) => 25,
        (Ty::I64 | Ty::Bool, Bin::BitOr) => 26,
        (Ty::I64, Bin::Xor) => 27,
        _ => return None,
    })
}

// Each tag consumes one value. A second conversion consumes the first result.
pub(crate) fn inline_cast(kind: Cast, from: Ty, to: Ty) -> Option<(i64, Option<i64>)> {
    Some(match (kind, from, to) {
        (Cast::RoundF32, Ty::F64, Ty::F64) => (DEMOTE, Some(PROMOTE)),
        (Cast::IntToFloat, Ty::I64, Ty::F64) => (76, None),
        (Cast::FloatToInt, Ty::F64, Ty::I64) => (SAT_I64, None),
        (Cast::Word, Ty::Bool, Ty::I64) => (BOOL_I32, Some(ZEXT)),
        (Cast::Word, Ty::I64, Ty::F64) | (Cast::Word, Ty::F64, Ty::I64) => (BITCAST, None),
        _ => return None,
    })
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

// Large joins otherwise rescan a phi's entire predecessor list on each
// incoming edge. Most lists are already in block order and need no copy.
const LINEAR_PHI_LIMIT: usize = 16;
type PhiIndex = HashMap<ValueId, Vec<(BlockId, ValueId)>>;

// Phi operands are read in their predecessor. Propagate other cross-block
// uses backwards only as far as the defining block. Sorted live-ins make
// the argument order independent of the worklist and hash table seeds.
struct Flow {
    reordered: PhiIndex,
    switches: HashMap<BlockId, switches::Switch>,
    live: Vec<BTreeSet<ValueId>>,
    starts: Vec<i64>,
    local_borrows: BTreeSet<ValueId>,
}

fn analyze(f: &MirFunc, access: Option<&OwnedRead>, optimize: bool) -> Result<Flow, String> {
    let mut reordered = PhiIndex::new();
    let mut local_borrows = BTreeSet::new();
    let mut defs = vec![None; f.types.len()];
    let mut live = vec![BTreeSet::new(); f.blocks.len()];
    let preds = f.preds();
    let mut work = Vec::new();
    let mut candidates = Vec::new();
    let consider_switches = optimize && f.blocks.len() > switches::MIN_CASES;
    for &v in &f.params {
        defs[v.index()] = Some(f.entry);
    }
    // Number select continuations adjacent to their source block.
    // Original edges always enter the first instruction of a block.
    let mut starts = Vec::with_capacity(f.blocks.len() + 1);
    let mut next = 0i64;
    for block in &f.blocks {
        starts.push(next);
        next += 1;
        for inst in &block.insts {
            // Joins declare a borrow. The typed verifier checks every incoming
            // edge, including backedges, so an owner cannot silently lose its role.
            if matches!(inst, Inst::Index { .. } | Inst::Phi { .. })
                && f.ty(inst.dest()) == Ty::HeapRef
                && !access.is_some_and(|j| j.owner == inst.dest())
            {
                local_borrows.insert(inst.dest());
            }
            for dest in inst.dests() {
                defs[dest.index()] = Some(block.id);
            }
            next += match inst {
                Inst::Index { dest, .. } if access.is_some_and(|j| j.result == *dest) => 2,
                _ if split_select(inst) => 1,
                // A terminal constructor checks the returned owner, then
                // either transfers it or reports failure and traps.
                Inst::Alloc { kind: MirAllocKind::Array, .. } => 2,
                _ => 0,
            };
        }
    }
    starts.push(next);
    for block in &f.blocks {
        // Most operands are local. Never put them on the worklist.
        let mut require = |at: BlockId, v: ValueId| {
            if defs[v.index()] != Some(at) {
                work.push((at, v));
            }
        };
        for inst in &block.insts {
            if let Inst::Phi { dest, args, .. } = inst {
                if block.id == f.entry {
                    return Err("unsupported entry phi".into());
                }
                if args.len() > LINEAR_PHI_LIMIT && !args.is_sorted_by_key(|&(pred, _)| pred) {
                    let mut sorted = args.clone();
                    // Stable sort preserves the first input for repeated edges.
                    sorted.sort_by_key(|&(pred, _)| pred);
                    reordered.insert(*dest, sorted);
                }
                for &(pred, value) in args {
                    require(pred, value);
                }
            } else if !matches!(inst, Inst::ClearWord { .. }) {
                // A verified callback clear becomes a false constant. Its
                // former root must not stay live across a dispatcher call.
                for v in inst.operands() {
                    require(block.id, v);
                }
            }
        }
        let term = block.term.as_ref().ok_or("missing terminator")?;
        if consider_switches && matches!(term, Terminator::Br { .. })
            && matches!(block.insts.last(), Some(Inst::Cmp { ty: Ty::I64, op: Cmp::Eq | Cmp::Ne, .. }))
        {
            candidates.push(block.id);
        }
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
    let switches = switches::plan(f, &candidates, &preds, &live, &reordered, &defs, &mut starts)?;
    Ok(Flow { live, starts, local_borrows, switches, reordered })
}

/// Number of eight-byte slots required by a successful package compilation.
/// Pass `!leaf.sites.is_empty()` as `checked`. Append an I64 address argument
/// exactly when the count is nonzero. The first field is always in a register.
/// A checked implementation reserves the second register for the status.
pub fn package_output_words(f: &MirFunc, checked: bool) -> usize {
    f.ret_more_tys.len() + usize::from(checked && f.ret_hi_ty.is_some())
}

// Only large candidates need a liveness preflight before batching.
#[cfg(feature = "leaves")]
pub(crate) fn check_pair_buffer(f: &MirFunc) -> Result<(), String> {
    if f.params.len() > 255 {
        return Err("package return requires room for an extra output pointer (255 parameters max)".into());
    }
    if f.types.len() > 255 && f.blocks.len() > 1 {
        let flow = analyze(f, None, false)?;
        for block in &f.blocks[1..] {
            let phis = block.insts.iter().take_while(|op| op.is_phi()).count();
            if phis + flow.live[block.id.index()].len() > 255 {
                return Err(format!("{}: package output pointer exceeds 256 block arguments", block.id));
            }
        }
    }
    Ok(())
}

// Test the MIR kind before lowering callback tokens to I64. They must
// still pass through a checked continuation, never a scalar operation.
fn split_select(inst: &Inst) -> bool {
    matches!(inst, Inst::Select { ty, .. } if !live_calls::scalar(*ty))
}

// A non-scalar select splits a MIR block into two wire blocks. Its continuation
// receives the chosen value followed by the live-through values. Compute
// those only in blocks containing selects, in one backwards traversal.
fn select_inputs(
    f: &MirFunc, block: BlockId, live: &[BTreeSet<ValueId>], reordered: &PhiIndex,
) -> Result<Vec<Vec<ValueId>>, String> {
    let b = f.block(block);
    let term = b.term.as_ref().ok_or("missing terminator")?;
    let mut needed: BTreeSet<_> = term.uses().collect();
    for to in term.successors() {
        edge_inputs(f, live, reordered, block, to, |v| {
            needed.insert(v);
            Ok(())
        })?;
    }
    let mut inputs = Vec::new();
    for inst in b.insts.iter().rev() {
        for dest in inst.dests() { needed.remove(&dest); }
        if split_select(inst) {
            if needed.len() >= 256 {
                return Err(format!("select in {block} exceeds 256 continuation parameters"));
            }
            inputs.push(needed.iter().copied().collect());
        }
        if !matches!(inst, Inst::Phi { .. } | Inst::ClearWord { .. }) {
            needed.extend(inst.operands());
        }
    }
    Ok(inputs)
}

fn edge_inputs(
    f: &MirFunc, live: &[BTreeSet<ValueId>], reordered: &PhiIndex, from: BlockId, to: BlockId,
    mut emit: impl FnMut(ValueId) -> Result<(), String>,
) -> Result<(), String> {
    // MIR verification requires phis to form a prefix.
    for inst in &f.block(to).insts {
        let Inst::Phi { dest, args, .. } = inst else { break };
        let input = if args.len() > LINEAR_PHI_LIMIT {
            let sorted = reordered.get(dest).unwrap_or(args);
            let at = sorted.partition_point(|&(pred, _)| pred < from);
            sorted.get(at).filter(|(pred, _)| *pred == from)
        } else {
            args.iter().find(|(pred, _)| *pred == from)
        };
        emit(input.ok_or("missing phi input")?.1)?;
    }
    for &v in &live[to.index()] {
        emit(v)?;
    }
    Ok(())
}

// Imports follow the optional trap reporter. Keep each signature and
// symbol in the same order, independent of instruction traversal order.
const MATH: [&str; 2] = ["pow", "fmod"];

fn math_index(op: &Bin) -> Option<usize> {
    match op {
        Bin::Pow => Some(0),
        Bin::Rem => Some(1),
        _ => None,
    }
}

// Ordinary I64 FFI calls. The caller supplies the target's atomic
// runtime at link time. Never substitute a non-atomic load/store pair.
const ATOMICS: [(u16, &str, &[i64]); 2] = [
    (common::MEM_CAS64_ID, "armature_cas64", &[3, 3, 3]),
    (common::MEM_FETCH_ADD64_ID, "armature_fetch_add64", &[3, 3]),
];

fn atomic_index(native_id: u16) -> Option<usize> {
    ATOMICS.iter().position(|&(id, _, _)| id == native_id)
}

const OWNER: i64 = 8;
const BORROW: i64 = 9;
const FEATURE_HANDLES: i64 = 128;

#[derive(Default)]
pub(crate) struct Tables {
    pub data: Vec<(String, Vec<i64>)>,
    // Only functions with verified, fully removable array lifetimes.
    pub skipped: HashMap<usize, Vec<bool>>,
    pub reads: HashMap<(usize, ValueId), usize>,
}

#[derive(Default)]
pub struct Imports {
    pub(crate) tables: Tables,
    // Set only by the mixed AOT provider. Checked leaves return the failure
    // to the enclosing Coil implementation instead of calling a hook.
    pub(crate) guard_status: Vec<bool>,
    pub bindings: Bindings,
    pub callbacks: callbacks::Bindings,
    functions: named::Functions,
    pub captures: bool,
    pub memory: bool,
    pub atomic_runtime: bool,
    pub balance_switches: bool,
    pub borrow_joins: bool,
    pub cleanup_on_unwind: bool,
    pub libm: bool,
    retain: Option<String>,
    release: Option<String>,
    length: Option<String>,
    read: Option<String>,
    try_length: Option<String>,
    try_read: Option<String>,
    borrow: Option<String>,
    write: Option<String>,
    replace: Option<String>,
    share: Option<String>,
    try_share: Option<String>,
    keep: Option<String>,
    try_keep: Option<String>,
    array: Option<String>,
}

impl Imports {
    pub fn function(&mut self, target: &str, handle: &str, symbol: &str, signature: &str)
        -> Result<(), String>
    {
        let dispatcher = self.callbacks.dispatcher(symbol, signature)?;
        self.functions.add(target, handle, dispatcher)
    }

    pub fn capture(&mut self, flag: &str, target: &str, symbol: &str, signature: &str)
        -> Result<(), String>
    {
        let dispatcher = self.callbacks.dispatcher(symbol, signature)?;
        self.captures = true;
        match flag {
            "--factory" => self.functions.add_factory(target, dispatcher),
            "--capture-all-in" => self.functions.add_all(target, dispatcher),
            "--capture-in" => self.functions.add_capture(target, true, dispatcher),
            "--capture" => self.functions.add_capture(target, false, dispatcher),
            _ => Err("unknown capture option".into()),
        }
    }

    pub fn check_cleanup(&self, typed: bool, tables: bool, arch: &str) -> Result<(), String> {
        if !self.cleanup_on_unwind { return Ok(()); }
        if !typed { return Err("--cleanup-on-unwind requires --typed".into()); }
        if !tables { return Err("--cleanup-on-unwind requires --unwind-tables".into()); }
        if self.release.is_none() { return Err("--cleanup-on-unwind requires --release".into()); }
        if !matches!(arch, "x86_64" | "aarch64" | "riscv64") {
            return Err("--cleanup-on-unwind requires Linux x86_64, aarch64 or riscv64".into());
        }
        Ok(())
    }

    pub fn check_options(&self, optimize: bool) -> Result<(), String> {
        if self.share.is_some() && self.try_share.is_some() {
            return Err("--share-row cannot be combined with --try-share-row".into());
        }
        if self.keep.is_some() && self.try_keep.is_some() {
            return Err("--keep-text cannot be combined with --try-keep-text".into());
        }
        if self.captures && !self.memory {
            return Err("--capture requires --allow-memory".into());
        }
        if !self.callbacks.is_empty() && self.managed() {
            return Err("--callback cannot be combined with managed handle hooks".into());
        }
        if self.borrow_joins && !optimize {
            return Err("--borrow-joins requires --optimize".into());
        }
        if self.balance_switches && !optimize {
            return Err("--balance-switches requires --optimize".into());
        }
        if self.atomic_runtime && !self.memory {
            return Err("--atomic-runtime requires --allow-memory".into());
        }
        Ok(())
    }

    pub fn managed(&self) -> bool {
        self.retain.is_some() || self.release.is_some() || self.length.is_some()
            || self.try_length.is_some() || self.try_read.is_some()
            || self.read.is_some() || self.borrow.is_some() || self.write.is_some() || self.array.is_some()
            || self.replace.is_some() || self.share.is_some() || self.try_share.is_some()
            || self.keep.is_some() || self.try_keep.is_some()
    }

    pub fn hook(&mut self, flag: &str, name: &str) -> Result<(), String> {
        let slot = match flag {
            "--retain-return" => &mut self.retain,
            "--release" => &mut self.release,
            "--array-len" => &mut self.length,
            "--array-borrow" => &mut self.borrow,
            "--array-read" => &mut self.read,
            "--try-row-len" => &mut self.try_length,
            "--try-row-read" => &mut self.try_read,
            "--array-write" => &mut self.write,
            "--array-replace" => &mut self.replace,
            "--share-row" => &mut self.share,
            "--try-share-row" => &mut self.try_share,
            "--keep-text" => &mut self.keep,
            "--try-keep-text" => &mut self.try_keep,
            "--array-new" => &mut self.array,
            _ => return Err(format!("unknown handle hook {flag}")),
        };
        if slot.is_some() || name.is_empty() || name.starts_with("--") || name.contains([',', '\0', '\n', '\r']) {
            return Err(format!("invalid or repeated {flag}"));
        }
        *slot = Some(name.into());
        Ok(())
    }
}

struct Calls<'a> {
    tables: &'a Tables,
    bodies: &'a [NativeBody],
    leaves: HashMap<u32, Option<live_guard::Guard>>,
    callbacks: Option<callbacks::Plan>,
    named: named::Plan,
    dispatchers: environments::Dispatchers,
    switches: bool,
    borrow_joins: bool,
    memory: crate::raw::Access,
    labels: HashMap<u32, Callee>,
    reporter: i64,
    propagate: bool,
    math: [Option<i64>; MATH.len()],
    atomics: [Option<i64>; ATOMICS.len()],
    bindings: &'a Bindings,
    first: i64,
    retain: Option<i64>,
    release: Option<i64>,
    length: Option<i64>,
    read: Option<i64>,
    try_length: Option<i64>,
    try_read: Option<i64>,
    borrow: Option<i64>,
    write: Option<i64>,
    replace: Option<i64>,
    share: Option<i64>,
    try_share: Option<i64>,
    keep: Option<i64>,
    try_keep: Option<i64>,
    array: Option<i64>,
}

// Ordinary entries borrow all HeapRef inputs. A counting compiler's
// consuming twin receives an independent owner for every such position.
fn owning(name: &str) -> bool {
    name.ends_with(common::OWN_TWIN_SUFFIX)
}

// The hook copies full-width words synchronously and returns one owner.
// Only the hook knows the heap layout. A zero result is a failed allocation.
fn array_call(
    f: &MirFunc, elems: &[ValueId], storage: u32, callee: i64,
    id: impl Fn(&ValueId) -> Result<i64, String>, out: &mut Vec<i64>, mut next: i64,
) -> Result<(i64, i64), String> {
    let count = elems.len() as i64;
    let element = elems.first().map(|&v| f.ty(v));
    // Keep Coil's F64 carrier even for explicitly rounded float32 values.
    // The runtime chooses whether the backing store can pack them.
    let valid = match u8::try_from(storage) {
        Ok(common::WORD_SCALAR) => matches!(element, None | Some(Ty::I64 | Ty::F64)),
        Ok(common::WORD_BYTE) => matches!(element, None | Some(Ty::I64 | Ty::Bool)),
        Ok(common::WORD_F32) => matches!(element, None | Some(Ty::F64)),
        _ => false,
    };
    if !valid {
        return Err("unsupported array storage or element type".into());
    }
    let address = next;
    if count == 0 {
        out.extend([CONST, 3, 0]);
    } else {
        out.extend([SLOT, count * 8, 8]);
    }
    next += 1;
    for (i, &v) in elems.iter().enumerate() {
        if Some(f.ty(v)) != element { return Err("mixed array elements".into()); }
        let mut word = id(&v)?;
        if element == Some(Ty::Bool) {
            out.extend([BOOL_I32, word, ZEXT, next]);
            word = next + 1;
            next += 2;
        }
        out.extend([STORE, address, i as i64 * 8, word]);
        next += 1;
    }
    out.extend([CONST, 3, count, CONST, 3, storage as i64]);
    let site = out.len() as i64;
    out.extend([CALL, callee, 3, address, next, next + 1]);
    Ok((next + 2, site))
}

struct ReadSites {
    length: i64,
    release: i64,
    cleanup: Option<i64>,
    extra: [i64; 3],
}

impl OwnedRead {
    fn emit(&self, f: &MirFunc, calls: &Calls, out: &mut Vec<i64>, block: i64,
            owner: i64, n: i64, at: Option<i64>) -> Result<ReadSites, String> {
        let length = calls.length.ok_or("owned vector requires --array-len")?;
        let release = calls.release.ok_or("owner release requires --release")?;
        let mut sites = ReadSites {
            length: out.len() as i64, release: 0, cleanup: None, extra: [0; 3],
        };
        if let Some(i) = at {
            let read = calls.read.ok_or("indexed read requires --array-read")?;
            out.extend([CALL, length, 1, owner, compare(Ty::I64, Cmp::ULt)?, i, n]);
            out.extend([BRANCH, n + 1, block + 1, 2, owner, i, block + 2, 1, owner]);

            let ty = f.ty(self.result);
            let convert = i64::from(ty != Ty::I64);
            out.extend([2, OWNER, 3, 2 + convert]);
            sites.extra[0] = out.len() as i64;
            out.extend([CALL, read, 2, 0, 1]);
            if convert != 0 {
                out.extend([if ty == Ty::Bool { TO_BOOL } else { BITCAST }, 2]);
            }
            sites.release = out.len() as i64;
            out.extend([CALL, release, 1, 0, RETURN, 2 + convert]);

            // A reporter need not return. Discharge the owner first.
            out.extend([1, OWNER, 3 + i64::from(calls.reporter >= 0)]);
            sites.cleanup = Some(out.len() as i64);
            out.extend([CALL, release, 1, 0, CONST, 3, 5, CONST, 3, self.result.0 as i64]);
            if calls.reporter >= 0 {
                sites.extra[1] = out.len() as i64;
                out.extend([CALL, calls.reporter, 2, 2, 3]);
            }
            sites.extra[2] = out.len() as i64;
            out.extend([TRAP, 2, 3]);
        } else {
            out.extend([CALL, length, 1, owner]);
            sites.release = out.len() as i64;
            out.extend([CALL, release, 1, owner, RETURN, n]);
        }
        Ok(sites)
    }
}

// Only the archive path may resolve external dependencies. The package
// paths borrow MIR that has passed the host's eligibility checks.
enum Definitions<'a> {
    Archive(&'a [NativeBody]),
    #[cfg(feature = "leaves")]
    Leaves(&'a [&'a NativeBody]),
    #[cfg(feature = "leaves")]
    Closed { selected: &'a [&'a NativeBody], checked: bool },
}

pub struct Group {
    pub generated: Vec<String>,
    // Generated definition, original lambda body and absolute CALL word.
    pub dispatch_sites: Vec<(usize, usize, i64)>,
    pub imports: Vec<String>,
    pub words: Vec<i64>,
    pub sites: HashMap<(usize, ValueId), i64>,
    // Only fallible sites have extra source positions. Scalar groups
    // retain a single offset per site and never allocate this table.
    // Zero is the magic word, never an instruction. Use it for unused
    // positions so adding the third offset doesn't grow a debug entry.
    pub extra_sites: HashMap<(usize, ValueId), [i64; 3]>,
}

impl Group {
    fn hook(&mut self, symbol: &Option<String>, result: i64, params: &[i64]) -> Result<Option<i64>, String> {
        symbol.as_deref().map(|name| self.import(name, result, params)).transpose()
    }

    fn import(&mut self, name: &str, result: i64, params: &[i64]) -> Result<i64, String> {
        self.import_signature(name, &[result], params)
    }

    fn import_signature(&mut self, name: &str, result: &[i64], params: &[i64]) -> Result<i64, String> {
        if self.imports.iter().any(|s| s == name) {
            return Err(format!("conflicting import {name}"));
        }
        let index = self.words[5] + self.words[6];
        self.words[6] += 1;
        if result.first() == Some(&PAIR) { self.words[3] |= FEATURE_PAIRS; }
        self.words.extend_from_slice(result);
        self.words.push(params.len() as i64);
        self.words.extend_from_slice(params);
        self.imports.push(name.into());
        Ok(index)
    }

    pub fn encode(
        bodies: &[NativeBody], lines: bool, report: bool, imports: &Imports, arch: &str, optimize: bool,
    ) -> Result<Self, String> {
        Self::encode_group(Definitions::Archive(bodies), lines, report, imports, arch, optimize)
    }

    // The mixed AOT provider already verified each MIR and proved there are
    // no calls. Keep archive labels, callback indices and imports out of it.
    #[cfg(feature = "leaves")]
    pub(crate) fn encode_verified_leaves(
        leaves: &[&NativeBody], status: Vec<bool>, arch: &str, optimize: bool,
    ) -> Result<Self, String> {
        let imports = Imports { guard_status: status, ..Default::default() };
        Self::encode_group(Definitions::Leaves(leaves), false, false, &imports, arch, optimize)
    }

    #[cfg(feature = "leaves")]
    pub(crate) fn encode_closed(
        selected: &[&NativeBody], arch: &str, optimize: bool,
    ) -> Result<Self, String> {
        let input = Definitions::Closed { selected, checked: false };
        Self::encode_group(input, false, false, &Imports::default(), arch, optimize)
    }

    // Every entry uses the same (low, status) ABI, even when the only
    // possible failure comes from a nested call.
    #[cfg(feature = "leaves")]
    pub(crate) fn encode_checked_group(
        selected: &[&NativeBody], arch: &str, optimize: bool,
    ) -> Result<Self, String> {
        let input = Definitions::Closed { selected, checked: true };
        Self::encode_group(input, false, false, &Imports::default(), arch, optimize)
    }

    fn encode_group(
        input: Definitions<'_>, lines: bool, report: bool, imports: &Imports, arch: &str, optimize: bool,
    ) -> Result<Self, String> {
        let (bodies, verified, closed, propagate): (&[NativeBody], &[&NativeBody], bool, bool) = match input {
            Definitions::Archive(bodies) => (bodies, &[], false, false),
            #[cfg(feature = "leaves")]
            Definitions::Leaves(leaves) => (&[], leaves, false, false),
            #[cfg(feature = "leaves")]
            Definitions::Closed { selected, checked } => (&[], selected, true, checked),
        };
        let status_for = |i: usize| propagate || imports.guard_status.get(i) == Some(&true);
        let definitions = || bodies.iter().chain(verified.iter().copied()).enumerate();
        let count = bodies.len() + verified.len();
        imports.check_options(optimize)?;
        let mut group = Self {
            generated: Vec::new(), dispatch_sites: Vec::new(), imports: Vec::new(),
            words: vec![0x41524d54, 1, 11, 1 | 2 | 1024, 0, count as i64, report as i64],
            sites: HashMap::new(),
            extra_sites: HashMap::new(),
        };
        if propagate { group.words[3] |= FEATURE_PROPAGATE; }
        if !imports.tables.data.is_empty() {
            group.words[3] |= FEATURE_TABLES | FEATURE_MEMORY;
            group.words.push(imports.tables.data.len() as i64);
            for (_, words) in &imports.tables.data {
                group.words.push(words.len() as i64);
                group.words.extend_from_slice(words);
            }
        }
        let release_word = group.words.len();
        if imports.cleanup_on_unwind {
            // Reserve the hook index before assigning any absolute instruction offsets.
            group.words[3] |= FEATURE_CLEANUP;
            group.words.push(-1);
        }
        let managed = imports.managed();
        if managed { group.words[3] |= FEATURE_HANDLES; }
        if imports.try_share.is_some() || imports.try_keep.is_some() {
            group.words[3] |= FEATURE_TRY_OWNER;
        }
        if imports.array.is_some() {
            if !imports.memory { return Err("--array-new requires --allow-memory".into()); }
            group.words[3] |= FEATURE_MEMORY | FEATURE_SLOTS | FEATURE_TRY_OWNER;
        }
        for body in bodies {
            let f = &body.mir;
            if f.entry.index() != 0 || !f.ret_more_tys.is_empty()
                || f.opaque_words
                || f.wait_owners.is_some() || f.emit_refusal.is_some()
            {
                return Err(format!("{}: expected a standalone body with at most two result words", body.name));
            }
            f.verify().map_err(|e| format!("{}: {e}", body.name))?;
        }
        // Resolve output buffers before encoding signatures. Only a verified
        // factory may replace a managed return with its caller's address.
        let named = if imports.callbacks.is_empty() { named::Plan::default() }
            else { imports.functions.plan(bodies, &imports.callbacks)? };
        let mut labels = HashMap::new();
        for (i, body) in definitions() {
            let f = &body.mir;
            let factory = named.factories.contains_key(&i);
            let result = f.ret_ty.ok_or_else(|| format!("{}: missing primary result", body.name))?;
            let tag = |ty, owned| {
                if ty == Ty::HeapRef {
                    if !managed {
                        return Err(format!("{}: HeapRef requires explicit handle hooks", body.name));
                    }
                    Ok(if owned { OWNER } else { BORROW })
                } else {
                    scalar(ty).map_err(|e| format!("{}: {e}", body.name))
                }
            };
            let status = status_for(i);
            let private_pair = !verified.is_empty() && f.ret_hi_ty.is_some();
            if !f.ret_more_tys.is_empty() && (!private_pair
                || f.ret_more_tys.len() > compiler::native_mir::MAX_CALL_RET_MORE
                || !f.ret_more_tys.iter().copied().all(live_calls::scalar))
            {
                return Err("expected scalar package result fields".into());
            }
            let buffer = factory || (private_pair && package_output_words(f, status) != 0);
            if status || private_pair {
                if report || !live_calls::scalar(result)
                    || f.ret_hi_ty.is_some_and(|high| !private_pair || !live_calls::scalar(high))
                {
                    return Err("expected scalar package results without reporter".into());
                }
                group.words[3] |= FEATURE_PAIRS;
                if status { group.words[3] |= FEATURE_GUARD_STATUS; }
                if buffer { group.words[3] |= FEATURE_MEMORY; }
                group.words.extend([PAIR, 3, 3]);
            } else if let Some(high) = f.ret_hi_ty {
                group.words[3] |= FEATURE_PAIRS;
                let field = |ty| pair_tag(ty).map_err(|e| format!("{}: {e}", body.name));
                group.words.extend([PAIR, field(result)?, field(high)?]);
            } else if factory {
                group.words.push(3);
            } else {
                group.words.push(tag(result, true)?);
            }
            if (closed || verified.is_empty()) && let Some(label) = body.entry {
                let prior = labels.insert(label.0, Callee {
                    index: i as i64, result, high: f.ret_hi_ty, option_tag: literal_tags(f),
                });
                if closed && prior.is_some() {
                    return Err(format!("duplicate group label {}", label.0));
                }
            }
            group.words.push(f.params.len() as i64 + i64::from(buffer));
            for &v in &f.params {
                if f.ty(v) == Ty::HeapRef && !imports.callbacks.is_empty() {
                    group.words.push(3); // provisional until callback forwarding is validated
                } else {
                    group.words.push(tag(f.ty(v), owning(&body.name))?);
                }
            }
            if buffer { group.words.push(3); }
        }
        if closed { live_calls::check_group(verified, &labels)?; }
        let mut dispatchers = environments::Dispatchers::default();
        let mut callbacks = if imports.callbacks.is_empty() { None } else {
            let plan = imports.callbacks.plan(bodies, &labels, &named)?;
            dispatchers = environments::Dispatchers::declare(&mut group, &imports.callbacks, &named)?;
            Some(plan)
        };
        let reporter = if report {
            group.words.extend([3, 2, 3, 3]); // I64 (I64 reason, I64 site)
            group.words[5]
        } else {
            -1
        };
        let mut math = [None; MATH.len()];
        let mut atomics = [None; ATOMICS.len()];
        if imports.libm || imports.atomic_runtime {
            let mut used = [false; MATH.len()];
            let mut atomic_used = [false; ATOMICS.len()];
            for inst in bodies.iter().flat_map(|b| &b.mir.blocks).flat_map(|b| &b.insts) {
                match inst {
                    Inst::Bin { ty: Ty::F64, op, .. } if imports.libm => {
                        if let Some(slot) = math_index(op) { used[slot] = true; }
                    }
                    Inst::HostInvoke { native_id, .. } if imports.atomic_runtime => {
                        if let Some(slot) = atomic_index(*native_id) { atomic_used[slot] = true; }
                    }
                    _ => {}
                }
            }
            for (slot, name) in MATH.into_iter().enumerate() {
                if used[slot] {
                    math[slot] = Some(group.import(name, 5, &[5, 5])?);
                }
            }
            for (slot, (_, name, params)) in ATOMICS.into_iter().enumerate() {
                if atomic_used[slot] {
                    atomics[slot] = Some(group.import(name, 3, params)?);
                }
            }
        }
        if let Some(plan) = &mut callbacks {
            dispatchers.bind(&mut group, &imports.callbacks, plan)?;
        }
        let mut calls = Calls {
            tables: &imports.tables, bodies, leaves: Default::default(),
            labels, reporter, propagate, math, atomics, callbacks, named, dispatchers,
            borrow_joins: imports.borrow_joins,
            switches: imports.balance_switches && !managed,
            memory: crate::raw::Access::new(imports.memory, arch)?,
            bindings: &imports.bindings,
            first: imports.bindings.signatures(&mut group.words, &mut group.imports, imports.memory)?,
            retain: group.hook(&imports.retain, OWNER, &[BORROW])?,
            release: group.hook(&imports.release, 6, &[OWNER])?,
            length: group.hook(&imports.length, 3, &[BORROW])?,
            borrow: group.hook(&imports.borrow, BORROW, &[BORROW, 3])?,
            read: group.hook(&imports.read, 3, &[BORROW, 3])?,
            try_length: group.hook(&imports.try_length, 3, &[BORROW])?,
            try_read: imports.try_read.as_deref().map(|name|
                group.import_signature(name, &[PAIR, 3, 3], &[BORROW, 3])).transpose()?,
            write: group.hook(&imports.write, 6, &[BORROW, 3, 3])?,
            replace: group.hook(&imports.replace, 6, &[BORROW, 3, OWNER])?,
            share: group.hook(&imports.share, OWNER, &[BORROW])?,
            try_share: group.hook(&imports.try_share, TRY_OWNER, &[BORROW])?,
            keep: group.hook(&imports.keep, OWNER, &[OWNER])?,
            try_keep: group.hook(&imports.try_keep, TRY_OWNER, &[ON_SUCCESS])?,
            array: group.hook(&imports.array, TRY_OWNER, &[3, 3, 3])?,
        };
        for (i, body) in definitions() {
            calls.reporter = if status_for(i) { -2 } else { reporter };
            let features = group.body(&body.mir, i, lines, owning(&body.name), !verified.is_empty(), &mut calls)
                .map_err(|e| format!("{}: {e}", body.name))?;
            group.words[3] |= features;
        }
        calls.dispatchers.emit(&mut group, &imports.callbacks, &calls.named, lines)?;
        if imports.borrow.is_some() { group.words[3] |= FEATURE_PROJECTIONS; }
        if imports.cleanup_on_unwind {
            group.words[release_word] = calls.release.ok_or("--cleanup-on-unwind requires --release")?;
        }
        // Keep groups readable by the earliest compatible reader.
        if !imports.tables.data.is_empty() {
            group.words[2] = 34;
        } else if propagate {
            group.words[2] = 29;
        } else if group.words[3] & FEATURE_GUARD_STATUS != 0 {
            group.words[2] = 28;
        } else if group.words[3] & FEATURE_SELECT != 0 {
            group.words[2] = 26;
        } else if imports.cleanup_on_unwind {
            group.words[2] = 22;
        } else if group.words[3] & FEATURE_SWITCH != 0 {
            group.words[2] = 21;
        } else if group.words[3] & FEATURE_MOVE != 0 {
            group.words[2] = 20;
        } else if group.words[3] & FEATURE_PROJECTIONS != 0 {
            group.words[2] = 14;
        } else if group.words[3] & FEATURE_BOUNDS != 0 {
            group.words[2] = 13;
        } else if group.words[3] & FEATURE_POWER != 0 {
            group.words[2] = 12;
        }
        Ok(group)
    }

    fn replacement(&mut self, plan: Replacement, index: usize, lines: bool, calls: &Calls)
        -> Result<i64, String>
    {
        let length = calls.length.ok_or("managed replacement requires --array-len")?;
        let replace = calls.replace.ok_or("managed replacement requires --array-replace")?;
        let release = calls.release.ok_or("managed replacement requires --release")?;
        let out = &mut self.words;
        let mut mark = |v, pos: usize| {
            if lines { self.sites.insert((index, v), pos as i64); }
        };
        // Parameters are the destination, index and source. Acquire the new
        // owner before releasing the source, even when both words are equal.
        let owned = plan.drops.is_some();
        let text = plan.keep.is_some();
        let fallible = if text { calls.try_keep.is_some() } else { calls.try_share.is_some() };
        let store_block = 1 + i64::from(fallible);
        let prepare_ops = 1 + i64::from(text); // retain and keep, or share
        let check_ops = 2 + i64::from(owned); // optional release, length, compare
        if fallible { out.extend([5, prepare_ops]); }
        else { out.extend([3, prepare_ops + check_ops]); }
        mark(plan.retain, out.len());
        if let Some(keep) = plan.keep {
            let retain = calls.retain.ok_or("string replacement requires --retain-return")?;
            let compact = calls.try_keep.or(calls.keep)
                .ok_or("string replacement requires --keep-text or --try-keep-text")?;
            out.extend([CALL, retain, 1, 2]);
            mark(keep, out.len());
            out.extend([CALL, compact, 1, 3]);
        } else {
            let share = calls.try_share.or(calls.share)
                .ok_or("row replacement requires --share-row or --try-share-row")?;
            out.extend([CALL, share, 1, 2]);
        }
        let result = 2 + prepare_ops;
        let child = if !fallible {
            result
        } else if owned {
            // A consuming row replacement keeps both inputs on either edge.
            out.extend([CHECK_OWNER, 1, 4, 0, 1, 2, result, 4, 2, 2, 0]);
            out.extend([4, OWNER, 3, OWNER, OWNER, check_ops]);
            3
        } else {
            // Success forwards only the destination, index and new owner.
            // On failure the string retain is still ours (ON_SUCCESS).
            out.extend([CHECK_OWNER, 1, 3, 0, 1, result, 4, i64::from(text)]);
            if text { out.push(3); }
            out.extend([3, BORROW, 3, OWNER, check_ops]);
            2
        };
        let length_id = child + 1 + i64::from(owned);
        if let Some((drop, _)) = plan.drops {
            mark(drop, out.len());
            out.extend([CALL, release, 1, 2]);
        }
        mark(plan.store, out.len());
        out.extend([CALL, length, 1, 0, compare(Ty::I64, Cmp::ULt)?, 1, length_id]);
        out.extend([BRANCH, length_id + 1, store_block, 3, 0, 1, child, store_block + 1]);
        if owned { out.extend([2, 0, child]); } else { out.extend([1, child]); }

        // Success transfers the temporary to the vector, including when
        // replacing a slot with the same object. Unit is the zero word.
        out.extend([3, if owned { OWNER } else { BORROW }, 3, OWNER, 2 + i64::from(owned)]);
        let store = out.len() as i64;
        out.extend([CALL, replace, 3, 0, 1, 2]);
        if let Some((_, drop)) = plan.drops {
            mark(drop, out.len());
            out.extend([CALL, release, 1, 0]);
        }
        out.extend([CONST, 3, 0, RETURN, 4 + i64::from(owned)]);

        // Failure has no store. Discharge every remaining obligation
        // before reporting, since the reporter is allowed to terminate.
        let n = 1 + i64::from(owned);
        out.push(n);
        if owned { out.push(OWNER); }
        out.extend([OWNER, n + 2 + i64::from(calls.reporter >= 0)]);
        if let Some((_, drop)) = plan.drops {
            if lines { self.extra_sites.insert((index, drop), [out.len() as i64, 0, 0]); }
            out.extend([CALL, release, 1, 0]);
        }
        if lines {
            self.extra_sites.insert((index, plan.keep.unwrap_or(plan.retain)), [out.len() as i64, 0, 0]);
        }
        out.extend([CALL, release, 1, n - 1, CONST, 3, 5, CONST, 3, plan.store.0 as i64]);
        let reason = 2 * n;
        let mut report = 0;
        if calls.reporter >= 0 {
            report = out.len() as i64;
            out.extend([CALL, calls.reporter, 2, reason, reason + 1]);
        }
        if lines { self.extra_sites.insert((index, plan.store), [store, report, out.len() as i64]); }
        out.extend([TRAP, reason, reason + 1]);
        if !fallible { return Ok(0); }

        // A failed preparation produced no owner. Release either the
        // temporary text retain or the two consuming row inputs.
        let drops = if owned { 2 } else { i64::from(text) };
        out.push(drops);
        out.extend((0..drops).map(|_| OWNER));
        out.push(drops + 2 + i64::from(calls.reporter >= 0));
        if let Some((source, destination)) = plan.drops {
            if lines { self.extra_sites.insert((index, source), [out.len() as i64, 0, 0]); }
            out.extend([CALL, release, 1, 0]);
            if lines { self.extra_sites.entry((index, destination)).or_default()[1] = out.len() as i64; }
            out.extend([CALL, release, 1, 1]);
        } else if text {
            if lines { self.extra_sites.insert((index, plan.retain), [out.len() as i64, 0, 0]); }
            out.extend([CALL, release, 1, 0]);
        }
        let site = plan.keep.unwrap_or(plan.retain);
        let reason = drops * 2;
        out.extend([CONST, 3, 0, CONST, 3, i64::from(site.0)]);
        if calls.reporter >= 0 {
            if lines { self.extra_sites.entry((index, site)).or_default()[1] = out.len() as i64; }
            out.extend([CALL, calls.reporter, 2, reason, reason + 1]);
        }
        if lines { self.extra_sites.entry((index, site)).or_default()[2] = out.len() as i64; }
        out.extend([TRAP, reason, reason + 1]);
        Ok(0)
    }

    fn body(
        &mut self, f: &MirFunc, index: usize, lines: bool, owned: bool, package: bool, calls: &mut Calls,
    ) -> Result<i64, String> {
        let reporter = calls.reporter;
        let propagate = calls.propagate;
        // The failing operation must remain identifiable after unwinding
        // through callers with identical local value numbers.
        let site_prefix = if propagate { (index as i64) << 32 } else { 0 };
        if let Some(plan) = Replacement::find(f, owned)? {
            return self.replacement(plan, index, lines, calls);
        }
        let rooted = calls.named.has_cleanup(index);
        let table_skip = calls.tables.skipped.get(&index);
        let access = if rooted || table_skip.is_some() { None } else { OwnedRead::find(f)? };
        let skipped = if rooted || table_skip.is_some() || access.is_some() { Vec::new() } else { loader_values(f)? };
        // Reuse normal borrowed phis and checked indexing. The backend
        // still verifies every edge and the complete borrow lifetime.
        let borrowed = access.as_ref().filter(|read| calls.borrow_joins && !owned
            && calls.try_length.is_none() && calls.try_read.is_none() && read.can_borrow(f))
            .map(|read| read.block);
        let access = access.filter(|_| borrowed.is_none());
        let Flow { mut live, mut starts, local_borrows, switches, reordered } = analyze(f, access.as_ref(), calls.switches)?;
        let mut checks = Vec::new();
        let mut share_inputs = BTreeSet::new();
        let extra_read_blocks = access.as_ref().map_or(0, |read| read.additional_blocks(calls));
        if let Some(read) = &access {
            let check_share = read.returned.is_some() && calls.try_share.is_some();
            if check_share || !read.calls.is_empty() {
                let (splits, inputs) = live_edges::plan(f, read, calls)?;
                checks = splits;
                if check_share { share_inputs = inputs; }
            }
            let added = 2 * (checks.len() as i64 + i64::from(check_share)) + extra_read_blocks;
            if added != 0 {
                for start in &mut starts[read.block.index() + 1..] { *start += added; }
            }
        }
        let ring = calls.named.rings.get(&index);
        let swap = ring.and_then(|r| r.swap.as_ref());
        let capacity = |id: usize| environments::size(calls.dispatchers.tags[id],
            calls.named.captures[id].fields.len());
        let factory = calls.named.factories.contains_key(&index);
        let buffer = factory || (package && package_output_words(f, reporter == -2) != 0);
        // The previous address is also the next spare, even if its last
        // ordinary use was in the loop header.
        if let Some(pair) = swap { live[2].insert(pair.previous); }
        let local = |v| {
            if f.ty(v) == Ty::HeapRef {
                if calls.callbacks.as_ref().is_some_and(|map| map.contains_key(&(index, v))) {
                    return Ok(3);
                }
                let borrowed = local_borrows.contains(&v) || (!owned && f.params.contains(&v));
                Ok(if borrowed { BORROW } else { OWNER })
            } else {
                scalar(f.ty(v))
            }
        };
        let mut features = 0;
        let out = &mut self.words;
        out.push(starts[f.blocks.len()]);
        let mut ids = HashMap::new();
        'blocks: for b in &f.blocks {
            if starts[b.id.index()] == starts[b.id.index() + 1] { continue; }
            let switch = switches.get(&b.id);
            ids.clear();
            // An output buffer, spare address or rotation offset follows
            // ordinary parameters, phis and live-through arguments.
            let mut extra = None;
            if b.id == f.entry {
                for &v in &f.params {
                    ids.insert(v, ids.len() as i64);
                }
                if buffer { extra = Some(ids.len() as i64); }
            } else {
                let start = out.len();
                out.push(0);
                let phis = b.insts.iter().filter_map(|inst| match inst {
                    Inst::Phi { dest, .. } => Some(*dest),
                    _ => None,
                });
                for v in phis.chain(live[b.id.index()].iter().copied()) {
                    ids.insert(v, ids.len() as i64);
                    out.push(local(v)?);
                }
                if buffer || (ring.is_some() && matches!(b.id.index(), 1 | 2)) {
                    extra = Some(ids.len() as i64);
                    out.push(3);
                }
                out[start] = ids.len() as i64 + i64::from(extra.is_some());
            }
            let mut block = starts[b.id.index()];
            let mut splits = if starts[b.id.index() + 1] > block + 1
                && b.insts.iter().any(split_select) {
                select_inputs(f, b.id, &live, &reordered)?
            } else {
                Vec::new()
            };
            let mut base = ids.len() as i64 + i64::from(extra.is_some());
            let mut next = base;
            let mut count = out.len();
            out.push(0);
            let terminal_read = access.as_ref().filter(|r| r.block == b.id);
            let mut retained = None;
            let mut option_tags = BTreeSet::new();
            // Each wide package call consumes its out-parameter synchronously.
            // A block-local slot dominates subsequent calls in that block,
            // and all results are loaded into SSA before the next call.
            let mut result_slot = None;
            let end = b.insts.len() - if switch.is_some() { 2 } else { 0 };
            let borrowed_tail = borrowed == Some(b.id);
            let borrowed_arm = matches!(b.term, Some(Terminator::Jump { dest }) if borrowed == Some(dest));
            for (pos, inst) in b.insts[..end].iter().enumerate() {
                let id = |v: &ValueId| ids.get(v).copied()
                    .ok_or_else(|| format!("missing {v} in {}", b.id));
                let dest = inst.dest();
                if !skipped.is_empty() && skipped[dest.index()] { continue; }
                if let Some(mask) = table_skip {
                    if mask[dest.index()] {
                        if lines && matches!(inst, Inst::RcInc { .. } | Inst::RcDec { .. }) {
                            self.sites.insert((index, dest), 0);
                        }
                        continue;
                    }
                    if let Inst::Index { array, index: at, .. } = inst
                        && let Some(&table) = calls.tables.reads.get(&(index, *array))
                    {
                        // Bounds precede scaling. The wire reader limits table
                        // byte sizes, so the checked index cannot wrap here.
                        features |= FEATURE_BOUNDS;
                        let len = calls.tables.data[table].1.len() as i64;
                        out.extend([CONST, 3, len]);
                        let check = out.len() as i64;
                        out.extend([CHECKED, BOUNDS, id(at)?, next, dest.0 as i64, reporter]);
                        if lines {
                            self.sites.insert((index, dest), check);
                            self.extra_sites.insert((index, dest), [out.len() as i64, 0, 0]);
                        }
                        out.extend([TABLE, table as i64, CONST, 3, 8,
                            22, next + 1, next + 3, 20, next + 2, next + 4,
                            LOAD, scalar(f.ty(dest))?, next + 5, 0]);
                        ids.insert(dest, next + 6);
                        next += 7;
                        continue;
                    }
                }
                // Only the validated cleanup sequence and incoming retains
                // disappear. The phi, index literal and scalar read survive.
                let erase = (borrowed_tail && (matches!(pos, 1 | 2) || pos + 3 >= end))
                    || (borrowed_arm && pos + 1 == end && matches!(inst, Inst::RcInc { .. }));
                if erase || (rooted && calls.named.skip(index, dest)) {
                    // Word zero is the header. Mark validated, erased release
                    // sites explicitly so missing real calls remain errors.
                    if lines && matches!(inst, Inst::RcDec { .. } | Inst::RcInc { .. }) {
                        self.sites.insert((index, dest), 0);
                    }
                    continue;
                }
                if let Some(read) = terminal_read.filter(|r| r.owner == dest) {
                    let mut owner = if let Some(row) = read.returned {
                        // Acquire a share before dropping the call result. The
                        // two owners may have the same bits but distinct lives.
                        let share = calls.try_share.or(calls.share)
                            .ok_or("returned row requires --share-row or --try-share-row")?;
                        let release = calls.release.ok_or("owner release requires --release")?;
                        let original = id(&row.original)?;
                        if lines { self.sites.insert((index, row.retain), out.len() as i64); }
                        out.extend([CALL, share, 1, original]);
                        let (acquired, source) = if calls.try_share.is_some() {
                            out[count] = next + 1 - base;
                            let (params, sites) = live_edges::share(f, out, block, &mut ids,
                                &share_inputs, original, next, release, reporter, row.retain)?;
                            if lines {
                                self.extra_sites.insert((index, row.release), [sites[0], 0, 0]);
                                self.extra_sites.insert((index, row.retain), [sites[1], sites[2], 0]);
                            }
                            block += 2;
                            count = out.len();
                            out.push(0);
                            base = params;
                            next = base;
                            (0, 1)
                        } else {
                            next += 1;
                            (next - 1, original)
                        };
                        if lines { self.sites.insert((index, row.release), out.len() as i64); }
                        out.extend([CALL, release, 1, source]);
                        next += 1;
                        acquired
                    } else {
                        id(&read.owner)?
                    };
                    for op in &b.insts[read.calls.clone()] {
                        let Inst::Call { dest, target, args, .. } = op else { unreachable!() };
                        let callee = &calls.labels[&target.0];
                        if checks.last().is_some_and(|check| check.dest == *dest) {
                            let release = calls.release.ok_or("owner release requires --release")?;
                            let (params, sites) = checks.pop().unwrap().emit(f, out, block, &mut ids,
                                owner, args, callee.index, release, &mut next,
                                calls.leaves[&target.0].as_ref().ok_or("missing arithmetic guard")?)?;
                            if lines { self.extra_sites.insert((index, *dest), sites); }
                            out[count] = next - base;
                            block += 2;
                            owner = 0;
                            base = params;
                            next = base;
                            count = out.len();
                            out.push(0);
                        }
                        if lines { self.sites.insert((index, *dest), out.len() as i64); }
                        out.extend([CALL, callee.index, args.len() as i64]);
                        for v in args {
                            out.push(*ids.get(v).ok_or("missing owned read helper argument")?);
                        }
                        ids.insert(*dest, next);
                        next += 1;
                    }
                    let at = match read.at {
                        None => None,
                        Some(ReadIndex::Value(v)) => Some(*ids.get(&v).ok_or("missing owned read index")?),
                        Some(ReadIndex::Literal(n)) => {
                            out.extend([CONST, 3, n]);
                            next += 1;
                            Some(next - 1)
                        }
                    };
                    let sites = if extra_read_blocks == 0 {
                        out[count] = next - base + 2;
                        read.emit(f, calls, out, block, owner, next, at)?
                    } else {
                        out[count] = next - base + 3;
                        read.emit_fallible(f, calls, out, block, owner, next, at)?
                    };
                    if lines {
                        self.sites.insert((index, read.result), sites.length);
                        self.sites.insert((index, read.release), sites.release);
                        if let Some(cleanup) = sites.cleanup {
                            self.extra_sites.insert((index, read.release), [cleanup, 0, 0]);
                            self.extra_sites.insert((index, read.result), sites.extra);
                        }
                    }
                    continue 'blocks;
                }
                if let Inst::Alloc { kind: MirAllocKind::Array, elems, kinds, .. } = inst {
                    let callee = calls.array.ok_or("array allocation requires --array-new")?;
                    if !matches!(b.insts.as_slice(), [.., Inst::Alloc { dest: v, .. },
                        Inst::RcInc { src, guard: None, .. }] if *v == dest && *src == dest)
                        || !matches!(&b.term, Some(Terminator::Return { lo: Some(v), hi: None, more })
                            if *v == dest && more.is_empty())
                    {
                        return Err("expected final array allocation, retain and return".into());
                    }
                    let (result, site) = array_call(f, elems, *kinds, callee, id, out, next)?;
                    out[count] = result + 1 - base;
                    out.extend([CHECK_OWNER, block + 1, 1, result, block + 2, 0]);
                    out.extend([1, OWNER, 0, RETURN, 0]);
                    // A zero return has no owner. No release or retain is valid.
                    out.extend([0, 2 + i64::from(reporter >= 0), CONST, 3, 0, CONST, 3, dest.0 as i64]);
                    let report = (reporter >= 0).then(|| {
                        let at = out.len() as i64;
                        out.extend([CALL, reporter, 2, 0, 1]);
                        at
                    });
                    if lines {
                        self.sites.insert((index, dest), site);
                        self.extra_sites.insert((index, dest), [report.unwrap_or(0), out.len() as i64, 0]);
                    }
                    out.extend([TRAP, 0, 1]);
                    continue 'blocks;
                }
                if f.ty(dest) == Ty::HeapRef && !matches!(inst, Inst::Call { .. })
                    && !local_borrows.contains(&dest)
                    && !calls.callbacks.as_ref().is_some_and(|map| map.contains_key(&(index, dest)))
                {
                    return Err(format!("unsupported managed definition at {dest}"));
                }
                let ty = local(dest)?;
                match inst {
                    Inst::Phi { .. } => continue,
                    Inst::Alloc { kind: MirAllocKind::Fn { .. }, elems, .. } => {
                        if lines { self.sites.insert((index, dest), 0); }
                        if let Some(capture) = calls.named.capture(index, dest) {
                            let tag = calls.dispatchers.tags[capture];
                            use environments::Storage;
                            let storage = if factory {
                                Storage::Caller(extra.ok_or("missing factory output")?)
                            } else if let Some(r) = ring.filter(|r| r.allocation == dest) {
                                Storage::Rotating(r, &mut extra)
                            } else {
                                Storage::Local
                            };
                            let slot = environments::snapshot(out, &mut next, tag, elems, id, storage)?;
                            ids.insert(dest, slot);
                            continue;
                        }
                        let token = calls.named.handle(index, dest).ok_or("unbound function target")?;
                        out.extend([CONST, 3, token]);
                    }
                    Inst::ClearWord { value, .. } if f.ty(dest) == Ty::Bool
                        && calls.callbacks.as_ref().is_some_and(|map| map.contains_key(&(index, *value))) =>
                    {
                        // A borrowed callback has no scanned root in this frame.
                        out.extend([CONST, 1, 0]);
                    }
                    Inst::Select { cond, then, els, ty, .. } if live_calls::scalar(*ty) => {
                        if f.ty(*cond) != Ty::Bool || f.ty(*then) != *ty || f.ty(*els) != *ty || f.ty(dest) != *ty {
                            return Err(format!("invalid scalar select at {dest}"));
                        }
                        features |= FEATURE_SELECT;
                        out.extend([SELECT, id(cond)?, id(then)?, id(els)?]);
                    }
                    Inst::Select { cond, then, els, .. } => {
                        let carry = splits.pop().ok_or("missing select continuation")?;
                        out[count] = next - base;
                        out.extend([BRANCH, id(cond)?]);
                        block += 1;
                        base = carry.len() as i64 + 1 + i64::from(extra.is_some());
                        for choice in [then, els] {
                            out.extend([block, base, id(choice)?]);
                            for v in &carry {
                                out.push(id(v)?);
                            }
                            out.extend(extra);
                        }
                        ids.clear();
                        ids.insert(dest, 0);
                        out.extend([base, ty]);
                        for v in carry {
                            ids.insert(v, ids.len() as i64);
                            out.push(local(v)?);
                        }
                        if extra.is_some() {
                            extra = Some(base - 1);
                            out.push(3);
                        }
                        count = out.len();
                        out.push(0);
                        next = base;
                        continue;
                    }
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
                            (Ty::I64, Bin::Pow) => {
                                features |= FEATURE_POWER;
                                Some(IPOW)
                            }
                            _ => None,
                        };
                        if *ty == Ty::F64 && let Some(slot) = math_index(op) {
                            let callee = calls.math[slot].ok_or("floating power or remainder requires --libm")?;
                            if lines {
                                self.sites.insert((index, dest), out.len() as i64);
                            }
                            out.extend([CALL, callee, 2, id(lhs)?, id(rhs)?]);
                        } else if let Some(tag) = checked {
                            if lines {
                                self.sites.insert((index, dest), out.len() as i64);
                            }
                            out.extend([CHECKED, tag, id(lhs)?, id(rhs)?, site_prefix | dest.0 as i64, reporter]);
                        } else {
                            let tag = inline_binary(*ty, *op)
                                .ok_or_else(|| format!("unsupported {ty:?} {op:?} at {dest}"))?;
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
                    Inst::Cast { kind, src, to, .. } => {
                        let from = f.ty(*src);
                        let (first, second) = inline_cast(*kind, from, *to).ok_or_else(||
                            format!("unsupported {kind:?} cast from {from:?} to {to:?} at {dest}"))?;
                        out.extend([first, id(src)?]);
                        if let Some(tag) = second {
                            out.extend([tag, next]);
                            next += 1;
                        }
                    }
                    Inst::Unary { op: MirUnaryOp::Not, src, .. } if f.ty(*src) == Ty::Bool => {
                        out.extend([NOT, id(src)?]);
                    }
                    Inst::Unary { op: MirUnaryOp::Not, src, .. } if f.ty(*src) == Ty::I64 => {
                        out.extend([TO_BOOL, id(src)?, NOT, next]);
                        next += 1;
                    }
                    Inst::Unary { op: MirUnaryOp::Neg, src, .. } if f.ty(*src) == Ty::I64 => {
                        out.extend([CONST, 3, 0]);
                        if lines {
                            self.sites.insert((index, dest), out.len() as i64);
                        }
                        out.extend([CHECKED, 21, next, id(src)?, site_prefix | dest.0 as i64, reporter]);
                        next += 1;
                    }
                    Inst::Unary { op: MirUnaryOp::Neg, src, .. } if f.ty(*src) == Ty::F64 => {
                        out.extend([65, id(src)?]);
                    }
                    Inst::Index { array, index: at, .. }
                    | Inst::StoreIndex { array, index: at, scalar: true, owned: None, .. } => {
                        // Guard even unchecked MIR. The proof from a different
                        // compiler pipeline is not part of this interface.
                        let length = calls.length.ok_or("indexed access requires --array-len")?;
                        // Keep the original SSA value as the result of a store.
                        // The runtime accepts a word and returns void.
                        let store = if let Inst::StoreIndex { value, .. } = inst {
                            let write = calls.write.ok_or("indexed write requires --array-write")?;
                            let source = id(value)?;
                            let bits = match f.ty(*value) {
                                Ty::I64 => source,
                                Ty::F64 => {
                                    out.extend([BITCAST, source]);
                                    next += 1;
                                    next - 1
                                }
                                Ty::Bool => {
                                    out.extend([BOOL_I32, source, ZEXT, next]);
                                    next += 2;
                                    next - 1
                                }
                                _ => return Err("unsupported indexed value".into()),
                            };
                            Some((write, source, bits))
                        } else {
                            None
                        };
                        features |= FEATURE_BOUNDS;
                        let handle = id(array)?;
                        let start = out.len() as i64;
                        out.extend([CALL, length, 1, handle]);
                        let check = out.len() as i64;
                        out.extend([CHECKED, BOUNDS, id(at)?, next, site_prefix | dest.0 as i64, reporter]);
                        if lines {
                            self.sites.insert((index, dest), start);
                            self.extra_sites.insert((index, dest), [check, out.len() as i64, 0]);
                        }
                        if let Some((write, source, bits)) = store {
                            out.extend([CALL, write, 3, handle, next + 1, bits]);
                            next += 3;
                            ids.insert(dest, source);
                            continue;
                        }
                        let read = if ty == BORROW {
                            calls.borrow.ok_or("managed read requires --array-borrow")?
                        } else {
                            calls.read.ok_or("indexed read requires --array-read")?
                        };
                        out.extend([CALL, read, 2, handle, next + 1]);
                        next += 2;
                        match f.ty(dest) {
                            Ty::I64 | Ty::HeapRef => {}
                            Ty::F64 | Ty::Bool => {
                                out.extend([if f.ty(dest) == Ty::Bool { TO_BOOL } else { BITCAST }, next]);
                                next += 1;
                            }
                            _ => return Err("unsupported indexed result".into()),
                        }
                    }
                    Inst::ArrayLen { array, .. } => {
                        let callee = calls.length.ok_or("array length requires --array-len")?;
                        if lines { self.sites.insert((index, dest), out.len() as i64); }
                        out.extend([CALL, callee, 1, id(array)?]);
                    }
                    Inst::RcDec { src, guard: None, .. } if f.ty(*src) == Ty::I64 => {
                        // Require a direct projection in this block and consume the
                        // proof once. The unit token has no usable wire value.
                        if !option_tags.remove(src) {
                            return Err("unproven option tag release".into());
                        }
                        continue;
                    }
                    Inst::RcInc { src, guard: None, .. } | Inst::RcDec { src, guard: None, .. }
                        if f.ty(*src) == Ty::HeapRef =>
                    {
                        let callee = if matches!(inst, Inst::RcInc { .. }) {
                            let transfer = match &b.term {
                                Some(Terminator::Return { lo: Some(v), .. }) => v == src,
                                Some(Terminator::Jump { dest }) => access.as_ref()
                                    .is_some_and(|j| j.returned.is_none() && *dest == j.block),
                                _ => false,
                            };
                            if !transfer || b.insts.last().map(Inst::dest) != Some(dest) {
                                return Err("retain must immediately precede return or an owning join".into());
                            }
                            retained = Some(next);
                            calls.retain.ok_or("retained result requires --retain-return")?
                        } else {
                            calls.release.ok_or("owner release requires --release")?
                        };
                        if lines { self.sites.insert((index, dest), out.len() as i64); }
                        out.extend([CALL, callee, 1, id(src)?]);
                        // MIR's unit token is never the new reference.
                        next += 1;
                        continue;
                    }
                    Inst::HostInvoke { native_id, .. } if matches!(*native_id,
                        common::MEM_LOAD8_ID..=common::MEM_STORE64_ID | common::MEM_COPY_ID) =>
                    {
                        calls.memory.emit(f, inst, id, out, &mut next)?;
                        features |= FEATURE_MEMORY;
                        if *native_id == common::MEM_COPY_ID { features |= FEATURE_MOVE; }
                        ids.insert(dest, next - 1);
                        continue;
                    }
                    Inst::HostInvoke { native_id, dest_hi, layout, args, .. } => {
                        if numeric::emit(f, inst, id, out, &mut next)? {
                            ids.insert(dest, next - 1);
                            continue;
                        }
                        let slot = atomic_index(*native_id)
                            .ok_or_else(|| format!("unsupported instruction in {}: {inst:?}", b.id))?;
                        let callee = calls.atomics[slot].ok_or_else(|| {
                            format!("atomic operation {native_id} requires --atomic-runtime")
                        })?;
                        let (_, name, params) = ATOMICS[slot];
                        if dest_hi.is_some() || *layout != 0 || f.ty(dest) != Ty::I64
                            || args.len() != params.len() || args.iter().any(|&v| f.ty(v) != Ty::I64)
                        {
                            return Err(format!("invalid atomic signature for {name}"));
                        }
                        if lines { self.sites.insert((index, dest), out.len() as i64); }
                        out.extend([CALL, callee, args.len() as i64]);
                        for v in args { out.push(id(v)?); }
                    }
                    Inst::ExternCall { .. } => {
                        if skipped.is_empty() { return Err("missing extern loader".into()); }
                        let site = calls.bindings.emit(f, inst, calls.first, id, out, &mut next)?;
                        if lines { self.sites.insert((index, dest), site); }
                    }
                    Inst::CallIndirect { callee, args, dicts: 0, pair: None, .. } => {
                        let dispatcher = calls.callbacks.as_ref().and_then(|map| map.get(&(index, *callee)))
                            .ok_or("unbound callback parameter")?;
                        if lines { self.sites.insert((index, dest), out.len() as i64); }
                        out.extend([CALL, *dispatcher as i64, 1 + args.len() as i64, id(callee)?]);
                        for v in args { out.push(id(v)?); }
                    }
                    Inst::Call { target, args, dest_hi, dest_more, .. } if package || dest_more.is_empty() => {
                        let callee = calls.labels.get(&target.0).ok_or("missing call target")?;
                        if callee.result != f.ty(dest) || callee.high != dest_hi.map(|v| f.ty(v)) {
                            return Err(format!("call result mismatch at {dest}"));
                        }
                        let target = calls.named.factories.get(&(callee.index as usize));
                        let words = dest_more.len() + usize::from(propagate && dest_hi.is_some());
                        let buffer = if words != 0 {
                            if dest_hi.is_none() || dest_more.len() > compiler::native_mir::MAX_CALL_RET_MORE {
                                return Err(format!("invalid wide call at {dest}"));
                            }
                            // Grow the declaration to the largest result in
                            // this block without another instruction scan.
                            let (address, size) = *result_slot.get_or_insert_with(|| {
                                features |= FEATURE_MEMORY | FEATURE_SLOTS;
                                out.extend([SLOT, 0, 8]);
                                next += 1;
                                (next - 1, out.len() - 2)
                            });
                            out[size] = out[size].max(8 * words as i64);
                            Some(address)
                        } else if let Some(&capture) = target {
                            // Factory results can overlap in lifetime and
                            // cannot use the scalar result scratch slot.
                            if factory {
                                // Never return a pointer to a wrapper's own stack.
                                Some(extra.ok_or("missing factory output")?)
                            } else if let Some(r) = ring.filter(|r| r.allocation == dest) {
                                if let Some(pair) = swap {
                                    // The factory writes into the spare while the
                                    // previous handle remains live until the backedge.
                                    Some(extra.replace(id(&pair.previous)?).ok_or("missing spare buffer")?)
                                } else {
                                    Some(r.address(out, &mut next, capacity(capture), &mut extra)?)
                                }
                            } else {
                                // A seed reused by the loop must fit both layouts.
                                let bytes = capacity(capture).max(swap.map_or(0, |pair| capacity(pair.step)));
                                out.extend([SLOT, bytes, 8]);
                                next += 1;
                                Some(next - 1)
                            }
                        } else { None };
                        if lines {
                            self.sites.insert((index, dest), out.len() as i64);
                        }
                        out.extend([CALL, callee.index, args.len() as i64 + i64::from(buffer.is_some())]);
                        for v in args {
                            out.push(id(v)?);
                        }
                        out.extend(buffer);
                        if propagate || dest_hi.is_some() {
                            let pair = next;
                            next += 1;
                            let registers = if propagate { 1 } else { 2 };
                            for (field, v) in inst.dests().enumerate() {
                                if field < registers {
                                    out.extend([FIELD, pair, field as i64]);
                                    if propagate {
                                        // On failure the low word is a site and no
                                        // output buffer field has been initialized.
                                        out.extend([FIELD, pair, 1, PROPAGATE, next, next + 1]);
                                        next += 2;
                                    }
                                } else {
                                    let address = buffer.ok_or("missing wide call slot")?;
                                    out.extend([LOAD, 3, address, 8 * (field - registers) as i64]);
                                }
                                // Archive F64 pairs use native float fields.
                                // Package pairs and buffer words use I64 bits.
                                let convert = match f.ty(v) {
                                    Ty::Bool => Some(TO_BOOL),
                                    Ty::F64 if package => Some(BITCAST),
                                    _ => None,
                                };
                                if let Some(op) = convert {
                                    out.extend([op, next]);
                                    next += 1;
                                }
                                ids.insert(v, next);
                                next += 1;
                            }
                            if callee.option_tag && let Some(high) = dest_hi { option_tags.insert(*high); }
                            continue;
                        }
                    }
                    _ => return Err(format!("unsupported instruction in {}: {inst:?}", b.id)),
                }
                ids.insert(dest, next);
                next += 1;
            }
            if ring.is_some() && b.id == f.entry {
                extra = Some(next);
                if let Some(pair) = swap {
                    out.extend([SLOT, capacity(pair.step), 8]);
                } else {
                    out.extend([CONST, 3, 0]);
                }
                next += 1;
            }
            out[count] = next - base;
            let id = |v: &ValueId| ids.get(v).copied()
                .ok_or_else(|| format!("missing outgoing {v} in {}", b.id));
            let edge = |out: &mut Vec<i64>, from: BlockId, to: BlockId| -> Result<(), String> {
                if to == f.entry {
                    return Err("unsupported jump to function entry".into());
                }
                let start = out.len();
                out.extend([starts[to.index()], 0]);
                // A validated owning join has exactly one phi, followed by
                // scalar live-ins. Only that phi takes the retained result.
                let mut transfer = retained;
                edge_inputs(f, &live, &reordered, from, to, |v| {
                    out.push(transfer.take().unwrap_or(id(&v)?));
                    Ok(())
                })?;
                if buffer || (ring.is_some() && matches!(to.index(), 1 | 2)) {
                    out.push(extra.ok_or("missing extra block argument")?);
                }
                out[start + 1] = (out.len() - start - 2) as i64;
                Ok(())
            };
            if let Some(plan) = switch {
                features |= FEATURE_SWITCH;
                out.extend([SWITCH, id(&plan.selector)?, plan.cases.len() as i64]);
                edge(out, plan.fallback.0, plan.fallback.1)?;
                for &(key, from, to) in &plan.cases {
                    out.push(key);
                    edge(out, from, to)?;
                }
                continue;
            }
            match b.term.as_ref().ok_or("missing terminator")? {
                Terminator::Return { lo: Some(lo), hi, more } => {
                    if more.len() != f.ret_more_tys.len() || (!more.is_empty() && (!package || !buffer))
                        || more.iter().zip(&f.ret_more_tys).any(|(&v, &ty)| f.ty(v) != ty)
                    {
                        return Err("invalid wide return".into());
                    }
                    let low = retained.unwrap_or(id(lo)?);
                    let status = reporter == -2;
                    if hi.is_none() && f.ret_hi_ty.is_none() && !status {
                        out.extend([RETURN, low]);
                        continue;
                    }
                    if retained.is_some() || Some(f.ty(*lo)) != f.ret_ty || hi.map(|h| f.ty(h)) != f.ret_hi_ty {
                        return Err("invalid pair return".into());
                    }
                    // Ordinary archive pairs retain native float fields. The
                    // private package ABI transports all fields as I64 bits.
                    let field = |out: &mut Vec<i64>, next: &mut i64, ty, value| match ty {
                        Ty::Bool => {
                            out.extend([BOOL_I32, value, ZEXT, *next]);
                            *next += 2;
                            *next - 1
                        }
                        Ty::F64 if package || status => {
                            out.extend([BITCAST, value]);
                            *next += 1;
                            *next - 1
                        }
                        _ => value,
                    };
                    let first = field(out, &mut next, f.ty(*lo), low);
                    let high = hi.map(|h| id(&h).map(|v| field(out, &mut next, f.ty(h), v))).transpose()?;
                    // Guard failures return immediately, before any writes to
                    // the caller's buffer. Only successful returns reach here.
                    if status && let Some(word) = high {
                        out.extend([STORE, extra.ok_or("missing high result slot")?, 0, word]);
                        next += 1;
                    }
                    for (i, &v) in more.iter().enumerate() {
                        let word = field(out, &mut next, f.ty(v), id(&v)?);
                        let offset = 8 * (i as i64 + i64::from(status));
                        out.extend([STORE, extra.ok_or("missing wide result slot")?, offset, word]);
                        next += 1;
                    }
                    let second = if status {
                        out.extend([CONST, 3, 0]);
                        next += 1;
                        next - 1
                    } else {
                        high.ok_or("missing high result")?
                    };
                    out[count] = next - base + 1;
                    out.extend([MAKE_PAIR, first, second, RETURN, next]);
                }
                Terminator::Jump { dest } => {
                    out.push(JUMP);
                    edge(out, b.id, *dest)?;
                }
                Terminator::Br { cond, taken, not_taken } => {
                    out.extend([BRANCH, id(cond)?]);
                    edge(out, b.id, *taken)?;
                    edge(out, b.id, *not_taken)?;
                }
                other => return Err(format!("unsupported terminator {other:?}")),
            }
        }
        Ok(features)
    }
}

#[cfg(all(test, feature = "leaves"))]
#[path = "test_layout.rs"]
mod test_layout;
#[cfg(all(test, feature = "leaves"))]
pub(crate) use test_layout::two_slot;

#[cfg(test)]
mod tests {
    use super::*;

    fn encode(f: &MirFunc) -> Result<Vec<i64>, String> {
        encode_with(f, HashMap::new())
    }

    fn encode_with(f: &MirFunc, labels: HashMap<u32, Callee>) -> Result<Vec<i64>, String> {
        f.verify()?;
        let mut group = Group { generated: Vec::new(), dispatch_sites: Vec::new(), imports: Vec::new(), words: Vec::new(), sites: HashMap::new(), extra_sites: HashMap::new() };
        let mut calls = Calls {
            tables: &Tables::default(), bodies: &[], leaves: Default::default(),
            memory: crate::raw::Access::Disabled,
            callbacks: None, named: named::Plan::default(), dispatchers: Default::default(),
            switches: false, borrow_joins: false,
            labels, reporter: -1, propagate: false, math: [None; MATH.len()], atomics: [None; ATOMICS.len()],
            bindings: &Bindings::default(), first: 0, retain: None, release: None,
            replace: None, share: None, try_share: None, keep: None, try_keep: None,
            length: Some(1), read: None, borrow: None, write: Some(2), array: None,
            try_length: None, try_read: None,
        };
        group.body(f, 0, false, false, false, &mut calls)?;
        Ok(group.words)
    }

    #[cfg(feature = "leaves")]
    #[test]
    fn wide_package_returns_forward_a_private_buffer_to_the_success_block() {
        use compiler::native_mir::MirBlock;
        let mut f = MirFunc::new("wide");
        f.params = (0..3).map(ValueId).collect();
        f.types = vec![Ty::I64, Ty::F64, Ty::Bool];
        f.ret_ty = Some(Ty::I64);
        f.ret_hi_ty = Some(Ty::F64);
        f.ret_more_tys = vec![Ty::Bool, Ty::F64, Ty::I64];
        f.blocks[0].term = Some(Terminator::Jump { dest: BlockId(1) });
        let mut exit = MirBlock::new(BlockId(1));
        exit.term = Some(Terminator::Return {
            lo: Some(ValueId(0)), hi: Some(ValueId(1)), more: vec![ValueId(2), ValueId(1), ValueId(0)],
        });
        f.blocks.push(exit);
        let mut body = NativeBody { name: "wide".into(), entry: None, mir: f };
        let encode = |b: &NativeBody, status| {
            Group::encode_verified_leaves(&[b], vec![status], "x86_64", false)
        };
        let plain = encode(&body, false).unwrap();
        assert_eq!(plain.words[3] & (FEATURE_GUARD_STATUS | FEATURE_MEMORY), FEATURE_MEMORY);
        assert_eq!(&plain.words[7..], &[
            PAIR, 3, 3, 4, 3, 5, 1, 3,
            2, 0, JUMP, 1, 4, 0, 1, 2, 3,
            4, 3, 5, 1, 3, 8,
            BITCAST, 1, BOOL_I32, 2, ZEXT, 5, STORE, 3, 0, 6,
            BITCAST, 1, STORE, 3, 8, 8, STORE, 3, 16, 0,
            MAKE_PAIR, 0, 4, RETURN, 11,
        ]);
        assert!(Group::encode(std::slice::from_ref(&body), false, false,
            &Imports::default(), "x86_64", false).is_err());
        let closed = Group::encode_closed(&[&body], "x86_64", false).unwrap();
        assert_eq!(closed.words, plain.words);

        body.mir.types.push(Ty::I64);
        body.mir.blocks[0].insts.push(Inst::Bin {
            dest: ValueId(3), op: Bin::Add, ty: Ty::I64, lhs: ValueId(0), rhs: ValueId(0),
        });
        if let Some(Terminator::Return { more, .. }) = &mut body.mir.blocks[1].term {
            more[2] = ValueId(3);
        }
        let checked = encode(&body, true).unwrap();
        assert_eq!(checked.words[2], 28);
        assert_eq!(checked.words[3] & (FEATURE_GUARD_STATUS | FEATURE_MEMORY),
            FEATURE_GUARD_STATUS | FEATURE_MEMORY);
        assert_eq!(&checked.words[7..], &[
            PAIR, 3, 3, 4, 3, 5, 1, 3,
            2, 1, CHECKED, 20, 0, 0, 3, -2, JUMP, 1, 5, 0, 1, 2, 4, 3,
            5, 3, 5, 1, 3, 3, 10,
            BITCAST, 1, STORE, 4, 0, 5,
            BOOL_I32, 2, ZEXT, 7, STORE, 4, 8, 8,
            BITCAST, 1, STORE, 4, 16, 10, STORE, 4, 24, 3,
            CONST, 3, 0, MAKE_PAIR, 0, 13, RETURN, 14,
        ]);
        body.mir.ret_more_tys[0] = Ty::I64;
        assert!(encode(&body, true).is_err());
        body.mir.ret_more_tys.pop();
        assert!(encode(&body, true).is_err());
    }

    #[cfg(feature = "leaves")]
    #[test]
    fn package_calls_load_every_result_before_reusing_the_largest_slot() {
        use compiler::native_mir::{Label, MirBlock};
        let leaf = |n: usize| {
            let mut f = MirFunc::new("repeat");
            f.params = vec![ValueId(0), ValueId(1)];
            f.types = vec![Ty::F64, Ty::Bool];
            f.ret_ty = Some(Ty::F64);
            f.ret_hi_ty = Some(Ty::Bool);
            f.ret_more_tys = f.types[..n].to_vec();
            f.blocks[0].term = Some(Terminator::Return {
                lo: Some(ValueId(0)), hi: Some(ValueId(1)), more: f.params[..n].to_vec(),
            });
            two_slot(NativeBody { name: "repeat".into(), entry: Some(Label(n as u32)), mir: f })
        };
        let (pair, triple, quad) = (leaf(0), leaf(1), leaf(2));
        let mut f = MirFunc::new("caller");
        f.params = pair.mir.params.clone();
        f.types = pair.mir.types.clone();
        f.ret_ty = Some(Ty::F64);
        let mut args = f.params.clone();
        for b in [&pair, &triple, &quad] {
            let i = f.types.len() as u32;
            f.types.extend([Ty::F64, Ty::Bool]);
            f.types.extend_from_slice(&b.mir.ret_more_tys);
            f.blocks[0].insts.push(Inst::Call {
                target: b.entry.unwrap(), args, dest: ValueId(i), dest_hi: Some(ValueId(i + 1)),
                dest_more: (i + 2..f.types.len() as u32).map(ValueId).collect(),
            });
            args = vec![ValueId(i), ValueId(i + 1)];
        }
        // v6 must survive the next call overwriting its former memory location.
        f.blocks[0].term = Some(Terminator::Jump { dest: BlockId(1) });
        let mut exit = MirBlock::new(BlockId(1));
        f.types.push(Ty::F64);
        exit.insts.push(Inst::Select {
            dest: ValueId(11), ty: Ty::F64, cond: ValueId(10), then: ValueId(6), els: ValueId(9),
        });
        exit.term = Some(Terminator::Return { lo: Some(ValueId(11)), hi: None, more: vec![] });
        f.blocks.push(exit);
        let caller = NativeBody { name: "caller".into(), entry: None, mir: f };
        let group = Group::encode_closed(&[&caller, &pair, &triple, &quad], "x86_64", false).unwrap();
        let required = FEATURE_MEMORY | FEATURE_SLOTS | FEATURE_PAIRS;
        assert_eq!(group.words[3] & required, required);
        assert!(group.words[7..].starts_with(&[
            5, 2, 5, 1, PAIR, 3, 3, 2, 5, 1,
            PAIR, 3, 3, 3, 5, 1, 3, PAIR, 3, 3, 3, 5, 1, 3,
            2, 22,
            CALL, 1, 2, 0, 1, FIELD, 2, 0, BITCAST, 3, FIELD, 2, 1, TO_BOOL, 5,
            SLOT, 16, 8,
            CALL, 2, 3, 4, 6, 7, FIELD, 8, 0, BITCAST, 9, FIELD, 8, 1, TO_BOOL, 11,
            LOAD, 3, 7, 0, BITCAST, 13,
            CALL, 3, 3, 10, 12, 7, FIELD, 15, 0, BITCAST, 16, FIELD, 15, 1, TO_BOOL, 18,
            LOAD, 3, 7, 0, BITCAST, 20, LOAD, 3, 7, 8, TO_BOOL, 22,
            JUMP, 1, 3, 14, 21, 23,
            3, 5, 5, 1, 1, SELECT, 2, 0, 1, RETURN, 3,
        ]));

        let checked = Group::encode_checked_group(&[&caller, &pair, &triple, &quad], "x86_64", false).unwrap();
        let required = required | FEATURE_GUARD_STATUS | FEATURE_PROPAGATE;
        assert_eq!(checked.words[2], 29);
        assert_eq!(checked.words[3] & required, required);
        // The second register now carries status. Even a pair needs a slot.
        // Each call checks both words before any conversion or slot access.
        assert!(checked.words[7..].starts_with(&[
            PAIR, 3, 3, 2, 5, 1, PAIR, 3, 3, 3, 5, 1, 3,
            PAIR, 3, 3, 3, 5, 1, 3, PAIR, 3, 3, 3, 5, 1, 3,
            2, 28, SLOT, 24, 8,
            CALL, 1, 3, 0, 1, 2, FIELD, 3, 0, FIELD, 3, 1, PROPAGATE, 4, 5, BITCAST, 6,
            LOAD, 3, 2, 0, TO_BOOL, 8,
            CALL, 2, 3, 7, 9, 2, FIELD, 10, 0, FIELD, 10, 1, PROPAGATE, 11, 12, BITCAST, 13,
            LOAD, 3, 2, 0, TO_BOOL, 15, LOAD, 3, 2, 8, BITCAST, 17,
            CALL, 3, 3, 14, 16, 2, FIELD, 19, 0, FIELD, 19, 1, PROPAGATE, 20, 21, BITCAST, 22,
            LOAD, 3, 2, 0, TO_BOOL, 24, LOAD, 3, 2, 8, BITCAST, 26, LOAD, 3, 2, 16, TO_BOOL, 28,
            JUMP, 1, 3, 18, 27, 29,
            3, 5, 5, 1, 4, SELECT, 2, 0, 1, BITCAST, 3, CONST, 3, 0, MAKE_PAIR, 4, 5, RETURN, 6,
        ]));
    }

    #[cfg(feature = "leaves")]
    #[test]
    fn loop_call_carries_values_and_the_original_output_pointer_not_the_scratch_slot() {
        use compiler::native_mir::{Label, MirBlock};
        let mut f = MirFunc::new("loop");
        f.params = vec![ValueId(0), ValueId(1), ValueId(2)];
        f.types = vec![Ty::I64, Ty::F64, Ty::Bool];
        f.ret_ty = Some(Ty::I64);
        f.ret_hi_ty = Some(Ty::F64);
        f.ret_more_tys = vec![Ty::Bool];

        let mut g = f.clone();
        g.types.extend([Ty::F64, Ty::Bool]);
        g.blocks[0].insts = vec![
            Inst::Unary { dest: ValueId(3), op: MirUnaryOp::Neg, src: ValueId(1) },
            Inst::Unary { dest: ValueId(4), op: MirUnaryOp::Not, src: ValueId(2) },
        ];
        g.blocks[0].term = Some(Terminator::Return {
            lo: Some(ValueId(0)), hi: Some(ValueId(3)), more: vec![ValueId(4)],
        });
        let step = two_slot(NativeBody { name: "step".into(), entry: Some(Label(7)), mir: g });

        let mut header = MirBlock::new(BlockId(1));
        let mut exit = MirBlock::new(BlockId(2));
        f.blocks[0].term = Some(Terminator::Jump { dest: header.id });
        for i in 0..3 {
            header.insts.push(Inst::Phi {
                dest: ValueId(3 + i), ty: f.ty(ValueId(i)),
                args: vec![(f.entry, ValueId(i)), (header.id, ValueId(6 + i))],
            });
        }
        f.types.extend_from_within(..3);
        f.types.extend_from_within(..3);
        header.insts.push(Inst::Call {
            target: Label(7), args: vec![ValueId(3), ValueId(4), ValueId(5)],
            dest: ValueId(6), dest_hi: Some(ValueId(7)), dest_more: vec![ValueId(8)],
        });
        header.term = Some(Terminator::Br { cond: ValueId(8), taken: header.id, not_taken: exit.id });
        // Return the float from before the last call. In checked mode
        // the new float overwrote the previous one in the scratch slot.
        exit.term = Some(Terminator::Return {
            lo: Some(ValueId(6)), hi: Some(ValueId(4)), more: vec![ValueId(8)],
        });
        f.blocks.extend([header, exit]);
        let caller = two_slot(NativeBody { name: "loop".into(), entry: None, mir: f });
        let selected = [&caller, &step];
        for body in selected { body.mir.verify().unwrap(); }
        // In both profiles v3 is the original output pointer and v4 is
        // the private call slot. Only v3 is passed to either successor.
        let start = 7 + 2 * 8; // header and two identical signatures
        let plain = Group::encode_closed(&selected, "x86_64", false).unwrap();
        assert!(plain.words[start..].starts_with(&[
            3, 0, JUMP, 1, 4, 0, 1, 2, 3,
            4, 3, 5, 1, 3, 7, SLOT, 8, 8, CALL, 1, 4, 0, 1, 2, 4,
            FIELD, 5, 0, FIELD, 5, 1, BITCAST, 7, LOAD, 3, 4, 0, TO_BOOL, 9,
            BRANCH, 10, 1, 4, 6, 8, 10, 3, 2, 4, 1, 6, 10, 3,
            4, 5, 3, 1, 3, 5, BITCAST, 0, BOOL_I32, 2, ZEXT, 5, STORE, 3, 0, 6,
            MAKE_PAIR, 1, 4, RETURN, 8,
        ]));
        let checked = Group::encode_checked_group(&selected, "x86_64", true).unwrap();
        assert!(checked.words[start..].starts_with(&[
            3, 0, JUMP, 1, 4, 0, 1, 2, 3,
            4, 3, 5, 1, 3, 9, SLOT, 16, 8, CALL, 1, 4, 0, 1, 2, 4,
            FIELD, 5, 0, FIELD, 5, 1, PROPAGATE, 6, 7,
            LOAD, 3, 4, 0, BITCAST, 9, LOAD, 3, 4, 8, TO_BOOL, 11,
            BRANCH, 12, 1, 4, 8, 10, 12, 3, 2, 4, 1, 8, 12, 3,
            4, 5, 3, 1, 3, 7, BITCAST, 0, STORE, 3, 0, 4, BOOL_I32, 2, ZEXT, 6,
            STORE, 3, 8, 7, CONST, 3, 0, MAKE_PAIR, 1, 9, RETURN, 10,
        ]));
    }

    #[cfg(feature = "leaves")]
    #[test]
    fn checked_group_uses_definition_order_for_failure_sites_and_no_scalar_slot() {
        use compiler::native_mir::Label;
        let mut f = MirFunc::new("checked");
        f.params = vec![ValueId(0)];
        f.types = vec![Ty::I64; 3];
        f.ret_ty = Some(Ty::I64);
        f.blocks[0].insts = vec![
            Inst::Unary { dest: ValueId(1), op: MirUnaryOp::Neg, src: ValueId(0) },
            Inst::Bin { dest: ValueId(2), ty: Ty::I64, op: Bin::Add, lhs: ValueId(1), rhs: ValueId(0) },
        ];
        f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(2)), hi: None, more: vec![] });
        let helper = NativeBody { name: f.name.clone(), entry: Some(Label(93)), mir: f };
        let mut f = MirFunc::new("caller");
        f.params = vec![ValueId(0)];
        f.types = vec![Ty::I64; 2];
        f.ret_ty = Some(Ty::I64);
        f.blocks[0].insts.push(Inst::Call {
            target: Label(93), args: f.params.clone(), dest: ValueId(1), dest_hi: None, dest_more: vec![],
        });
        f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(1)), hi: None, more: vec![] });
        let caller = NativeBody { name: f.name.clone(), entry: None, mir: f };
        let checked = Group::encode_checked_group(&[&caller, &helper], "aarch64", true).unwrap();
        assert_eq!(checked.words[3] & (FEATURE_MEMORY | FEATURE_SLOTS), 0);
        assert_eq!(&checked.words[7..], &[
            PAIR, 3, 3, 1, 3, PAIR, 3, 3, 1, 3,
            1, 6, CALL, 1, 1, 0, FIELD, 1, 0, FIELD, 1, 1, PROPAGATE, 2, 3,
            CONST, 3, 0, MAKE_PAIR, 4, 5, RETURN, 6,
            1, 5, CONST, 3, 0, CHECKED, 21, 1, 0, (1 << 32) | 1, -2,
            CHECKED, 20, 2, 0, (1 << 32) | 2, -2, CONST, 3, 0, MAKE_PAIR, 3, 4, RETURN, 5,
        ]);
        let leaves = Group::encode_verified_leaves(&[&helper, &helper], vec![true, true], "aarch64", true).unwrap();
        assert_eq!(leaves.words[2], 28);
        assert_eq!(leaves.words.iter().filter(|&&w| w == CHECKED).count(), 4);
        assert!(leaves.words.iter().all(|&w| w < 1 << 32));
    }

    fn atomic_body(native_id: u16, args: Vec<ValueId>) -> NativeBody {
        let mut f = MirFunc::new("atomic");
        f.ret_ty = Some(Ty::I64);
        f.params = vec![ValueId(0), ValueId(1), ValueId(2)];
        f.types = vec![Ty::I64; 4];
        f.blocks[0].insts.push(Inst::HostInvoke {
            dest: ValueId(3), dest_hi: None, layout: 0, native_id, args,
        });
        f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(3)), hi: None, more: vec![] });
        NativeBody { name: "atomic".into(), entry: None, mir: f }
    }

    #[test]
    fn cleanup_requires_typed_linux_tables_and_release() {
        let mut imports = Imports::default();
        imports.check_cleanup(false, false, "x86_64-windows").unwrap();
        imports.cleanup_on_unwind = true;
        assert!(imports.check_cleanup(false, true, "x86_64").unwrap_err().contains("--typed"));
        assert!(imports.check_cleanup(true, false, "x86_64").unwrap_err().contains("--unwind-tables"));
        assert!(imports.check_cleanup(true, true, "x86_64").unwrap_err().contains("--release"));
        imports.hook("--release", "drop_owner").unwrap();
        for arch in ["x86_64", "aarch64", "riscv64"] {
            imports.check_cleanup(true, true, arch).unwrap();
        }
        for arch in ["x86_64-macos", "aarch64-macos", "x86_64-windows", "unknown"] {
            assert!(imports.check_cleanup(true, true, arch).unwrap_err().contains("Linux"));
        }
    }

    #[test]
    fn cleanup_header_uses_absolute_release_index_and_shifts_debug_sites() {
        let bodies = [atomic_body(common::MEM_FETCH_ADD64_ID, vec![ValueId(1), ValueId(0)])];
        let mut imports = Imports { memory: true, atomic_runtime: true, ..Default::default() };
        imports.hook("--retain-return", "retain").unwrap();
        imports.hook("--release", "drop_owner").unwrap();
        imports.hook("--array-len", "length").unwrap();
        let encode = |opts: &Imports| Group::encode(&bodies, true, true, opts, "x86_64", false).unwrap();
        let plain = encode(&imports);
        imports.cleanup_on_unwind = true;
        let cleanup = encode(&imports);
        assert_eq!(plain.words[2], 11);
        assert_eq!(plain.words[3] & FEATURE_CLEANUP, 0);
        assert_eq!(cleanup.words[2], 22);
        assert_eq!(cleanup.words[3], plain.words[3] | FEATURE_CLEANUP);
        assert_eq!(cleanup.imports, ["armature_fetch_add64", "retain", "drop_owner", "length"]);
        // One definition, then reporter, atomic helper, retain, release, length.
        assert_eq!(&cleanup.words[5..8], &[1, 5, 4]);
        assert_eq!(&cleanup.words[8..], &plain.words[7..]);
        let key = (0, ValueId(3));
        assert_eq!(cleanup.sites[&key], plain.sites[&key] + 1);
    }

    #[test]
    fn fallible_row_imports_preserve_ordinary_hooks_and_pair_shape() {
        let mut imports = Imports::default();
        let encode = |opts: &Imports| Group::encode(&[], false, false, opts, "x86_64", false);
        imports.hook("--try-row-len", "try_len").unwrap();
        let group = encode(&imports).unwrap();
        assert_eq!(group.words[3] & (FEATURE_HANDLES | FEATURE_PAIRS), FEATURE_HANDLES);
        assert_eq!(&group.words[6..], &[1, 3, 1, BORROW]);

        imports.hook("--array-len", "len").unwrap();
        imports.hook("--array-read", "read").unwrap();
        imports.hook("--try-row-read", "try_read").unwrap();
        let group = encode(&imports).unwrap();
        assert_eq!(group.imports, ["len", "read", "try_len", "try_read"]);
        assert_ne!(group.words[3] & FEATURE_PAIRS, 0);
        assert_eq!(&group.words[6..], &[
            4, 3, 1, BORROW, 3, 2, BORROW, 3,
            3, 1, BORROW, PAIR, 3, 3, 2, BORROW, 3,
        ]);
    }

    #[test]
    fn fallible_share_borrows_its_source_without_requiring_raw_memory() {
        let mut imports = Imports::default();
        imports.hook("--try-share-row", "acquire").unwrap();
        let group = Group::encode(&[], false, false, &imports, "x86_64", false).unwrap();
        let features = FEATURE_HANDLES | FEATURE_TRY_OWNER;
        assert_eq!(group.words[3] & (features | FEATURE_MEMORY | FEATURE_SLOTS), features);
        assert_eq!(&group.words[6..], &[1, TRY_OWNER, 1, BORROW]);
        imports.hook("--share-row", "share").unwrap();
        assert!(imports.check_options(false).unwrap_err().contains("cannot be combined"));
    }

    #[test]
    fn fallible_text_keep_transfers_the_retained_owner_only_on_success() {
        let mut imports = Imports::default();
        imports.hook("--try-keep-text", "try_keep").unwrap();
        assert!(imports.managed());
        imports.check_options(false).unwrap(); // unused hooks do not require a retain
        imports.hook("--retain-return", "retain").unwrap();
        let group = Group::encode(&[], false, false, &imports, "x86_64", false).unwrap();
        assert_eq!(group.imports, ["retain", "try_keep"]);
        let features = FEATURE_HANDLES | FEATURE_TRY_OWNER;
        assert_eq!(group.words[3] & (features | FEATURE_MEMORY | FEATURE_SLOTS), features);
        assert_eq!(&group.words[6..], &[2, OWNER, 1, BORROW, TRY_OWNER, 1, ON_SUCCESS]);
        imports.hook("--keep-text", "keep").unwrap();
        assert!(imports.check_options(false).unwrap_err().contains("cannot be combined"));
    }

    #[test]
    fn fallible_handle_hooks_require_distinct_valid_symbols() {
        for flag in ["--try-row-len", "--try-row-read", "--try-share-row", "--try-keep-text"] {
            let mut imports = Imports::default();
            for name in ["", "--release", "a,b", "a\0b", "a\nb", "a\rb"] {
                assert!(imports.hook(flag, name).is_err());
            }
            assert!(!imports.managed());
            imports.hook(flag, "row").unwrap();
            assert!(imports.managed());
            assert!(imports.hook(flag, "other").is_err());
            imports.hook("--array-len", "row").unwrap();
            let err = Group::encode(&[], false, false, &imports, "x86_64", false).err().unwrap();
            assert_eq!(err, "conflicting import row");
        }
    }

    #[test]
    fn atomic_imports_follow_the_reporter_and_only_include_selected_helpers() {
        let imports = Imports { memory: true, atomic_runtime: true, libm: true, ..Default::default() };
        for (host, symbol, args, expected) in [
            (common::MEM_CAS64_ID, "armature_cas64", vec![ValueId(2), ValueId(0), ValueId(1)],
                vec![CALL, 2, 3, 2, 0, 1, RETURN, 3]),
            (common::MEM_FETCH_ADD64_ID, "armature_fetch_add64", vec![ValueId(1), ValueId(0)],
                vec![CALL, 2, 2, 1, 0, RETURN, 3]),
        ] {
            let body = atomic_body(host, args);
            let group = Group::encode(&[body], true, true, &imports, "riscv64", false).unwrap();
            assert_eq!(group.imports, [symbol]);
            assert_eq!(group.words[6], 2); // reporter plus the requested helper
            assert_eq!(group.words[3], 1 | 2 | 1024); // no inline memory operations
            let site = group.sites[&(0, ValueId(3))] as usize;
            assert_eq!(&group.words[site..], expected);
        }
        let load = atomic_body(common::MEM_LOAD64_ID, vec![ValueId(0)]);
        let group = Group::encode(&[load], false, false, &imports, "aarch64", false).unwrap();
        assert!(group.imports.is_empty());
    }

    #[test]
    fn atomic_host_requires_both_options_and_unambiguous_symbols() {
        let body = atomic_body(common::MEM_FETCH_ADD64_ID, vec![ValueId(0), ValueId(1)]);
        let encode = |opts: &Imports| Group::encode(std::slice::from_ref(&body), false, false, opts, "x86_64", false);
        let mut opts = Imports::default();
        opts.atomic_runtime = true;
        assert!(encode(&opts).err().unwrap().contains("--allow-memory"));
        opts.memory = true;
        opts.atomic_runtime = false;
        assert!(encode(&opts).err().unwrap().contains("--atomic-runtime"));
        opts.atomic_runtime = true;
        opts.bindings.add("other", "armature_fetch_add64", "i64,i64,i64").unwrap();
        assert!(encode(&opts).err().unwrap().contains("conflicting import"));
    }

    #[test]
    fn atomic_helpers_require_exact_single_word_signatures() {
        let imports = Imports { atomic_runtime: true, memory: true, ..Default::default() };
        let cas = || atomic_body(common::MEM_CAS64_ID, vec![ValueId(0), ValueId(1), ValueId(2)]);
        let reject = |body| assert!(Group::encode(&[body], false, false, &imports, "x86_64", false).is_err());
        reject(atomic_body(common::MEM_CAS64_ID, vec![ValueId(0), ValueId(1)]));
        reject(atomic_body(common::MEM_FETCH_ADD64_ID, vec![ValueId(0), ValueId(1), ValueId(2)]));
        for index in 0..4 {
            let mut bad = cas();
            bad.mir.types[index] = Ty::F64;
            if index == 3 { bad.mir.ret_ty = Some(Ty::F64); }
            reject(bad);
        }
        let mut tagged = cas();
        if let Inst::HostInvoke { layout, .. } = &mut tagged.mir.blocks[0].insts[0] {
            *layout = 4;
        }
        reject(tagged);
        let mut pair = cas();
        pair.mir.types.push(Ty::I64);
        if let Inst::HostInvoke { dest_hi, .. } = &mut pair.mir.blocks[0].insts[0] {
            *dest_hi = Some(ValueId(4));
        }
        reject(pair);
    }

    #[test]
    fn copy_requires_memory_and_upgrades_only_groups_using_move() {
        let mut f = MirFunc::new("move_bytes");
        f.ret_ty = Some(Ty::I64);
        f.params = vec![ValueId(0), ValueId(1), ValueId(2)];
        f.types = vec![Ty::I64; 4];
        f.blocks[0].insts.push(Inst::HostInvoke {
            dest: ValueId(3), dest_hi: None, layout: 0, native_id: common::MEM_COPY_ID,
            args: vec![ValueId(2), ValueId(0), ValueId(1)],
        });
        f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(3)), hi: None, more: vec![] });
        let mut bodies = [NativeBody { name: "move_bytes".into(), entry: None, mir: f }];
        let mut imports = Imports::default();
        assert!(Group::encode(&bodies, false, false, &imports, "riscv64", false).is_err());
        imports.memory = true;
        let group = Group::encode(&bodies, true, false, &imports, "riscv64", false).unwrap();
        assert_eq!(group.words[2], 20);
        assert_eq!(group.words[3], 1 | 2 | 1024 | FEATURE_MEMORY | FEATURE_MOVE);
        assert!(group.words.ends_with(&[1, 1, 113, 2, 0, 1, RETURN, 3]));
        assert!(group.imports.is_empty());
        for i in 0..4 {
            bodies[0].mir.types[i] = Ty::F64;
            assert!(Group::encode(&bodies, false, false, &imports, "x86_64", false).is_err());
            bodies[0].mir.types[i] = Ty::I64;
        }
        bodies[0].mir.blocks[0].insts[0] = Inst::HostInvoke {
            dest: ValueId(3), dest_hi: None, layout: 0, native_id: common::MEM_LOAD64_ID,
            args: vec![ValueId(0)],
        };
        let group = Group::encode(&bodies, false, false, &imports, "x86_64", false).unwrap();
        assert_eq!(group.words[2], 11);
        assert_eq!(group.words[3], 1 | 2 | 1024 | FEATURE_MEMORY);
    }

    #[test]
    fn pair_high_word_is_defined_after_select_and_live_on_next_edge() {
        let mut f = MirFunc::new("pick_flag");
        f.params = vec![ValueId(0), ValueId(1), ValueId(2)];
        f.types = vec![Ty::Bool, Ty::I64, Ty::I64, Ty::I64, Ty::I64, Ty::Bool];
        f.ret_ty = Some(Ty::Bool);
        let mut exit = f.blocks[0].clone();
        exit.id = BlockId(1);
        exit.term = Some(Terminator::Return { lo: Some(ValueId(5)), hi: None, more: vec![] });
        f.blocks.push(exit);
        f.blocks[0].insts = vec![
            Inst::Select { dest: ValueId(3), ty: Ty::I64, cond: ValueId(0), then: ValueId(1), els: ValueId(2) },
            Inst::Call { dest: ValueId(4), target: compiler::native_mir::Label(9),
                         dest_hi: Some(ValueId(5)), dest_more: vec![], args: vec![ValueId(3)] },
        ];
        f.blocks[0].term = Some(Terminator::Jump { dest: BlockId(1) });
        let labels = |high| HashMap::from([(9, Callee {
            index: 1, result: Ty::I64, high: Some(high), option_tag: false,
        })]);
        assert_eq!(encode_with(&f, labels(Ty::Bool)).unwrap(), [
            2, 5, SELECT, 0, 1, 2,
            CALL, 1, 1, 3, FIELD, 4, 0, FIELD, 4, 1, TO_BOOL, 6, JUMP, 1, 1, 7,
            1, 1, 0, RETURN, 0,
        ]);
        assert!(encode_with(&f, labels(Ty::I64)).unwrap_err().contains("call result mismatch"));
        assert!(pair_tag(Ty::HeapRef).is_err());
    }

    #[test]
    fn release_requires_one_proven_high_word_in_the_same_block() {
        let mut f = MirFunc::new("consume_tag");
        f.ret_ty = Some(Ty::I64);
        f.types = vec![Ty::I64, Ty::I64, Ty::Bool, Ty::Bool];
        f.blocks[0].insts = vec![
            Inst::Call { dest: ValueId(0), target: compiler::native_mir::Label(9),
                         dest_hi: Some(ValueId(1)), dest_more: vec![], args: vec![] },
            Inst::RcDec { dest: ValueId(2), src: ValueId(1), guard: None },
        ];
        f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(0)), hi: None, more: vec![] });
        let labels = |option_tag| HashMap::from([(9, Callee {
            index: 1, result: Ty::I64, high: Some(Ty::I64), option_tag,
        })]);
        assert!(encode_with(&f, labels(false)).unwrap_err().contains("unproven option tag"));
        assert_eq!(encode_with(&f, labels(true)).unwrap(),
                   [1, 3, CALL, 1, 0, FIELD, 0, 0, FIELD, 0, 1, RETURN, 1]);
        f.blocks[0].insts.push(Inst::RcDec { dest: ValueId(3), src: ValueId(1), guard: None });
        assert!(encode_with(&f, labels(true)).unwrap_err().contains("unproven option tag"));
    }

    #[test]
    fn every_option_exit_must_return_a_literal_tag() {
        let mut f = MirFunc::new("option");
        f.ret_hi_ty = Some(Ty::I64);
        f.blocks[0].insts.push(Inst::Const { dest: ValueId(1), c: MirConst::I64(0) });
        f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(0)), hi: Some(ValueId(1)), more: vec![] });
        let mut other = f.blocks[0].clone();
        other.id = BlockId(1);
        other.term = Some(Terminator::Return { lo: Some(ValueId(0)), hi: Some(ValueId(2)), more: vec![] });
        f.blocks.push(other);
        assert!(!literal_tags(&f));
        for n in [1, 2, -1] {
            f.blocks[1].insts[0] = Inst::Const { dest: ValueId(2), c: MirConst::I64(n) };
            assert_eq!(literal_tags(&f), n == 1);
        }
    }

    #[test]
    fn store_yields_original_value_and_rechecks_unchecked_indices() {
        for ty in [Ty::I64, Ty::F64, Ty::Bool] {
            let mut f = MirFunc::new("store");
            f.params = vec![ValueId(0), ValueId(1), ValueId(2)];
            f.types = vec![Ty::HeapRef, Ty::I64, ty, ty];
            f.ret_ty = Some(ty);
            f.blocks[0].insts.push(Inst::StoreIndex {
                dest: ValueId(3), array: ValueId(0), index: ValueId(1), value: ValueId(2),
                unchecked: true, scalar: true, owned: None,
            });
            f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(3)), hi: None, more: vec![] });
            let words = encode(&f).unwrap();
            assert!(words.windows(2).any(|w| w == [CHECKED, BOUNDS]));
            assert!(words.ends_with(&[RETURN, 2]));
            if let Inst::StoreIndex { scalar, .. } = &mut f.blocks[0].insts[0] {
                *scalar = false;
            }
            assert!(encode(&f).is_err());
        }
    }

    #[test]
    fn array_storage_requires_matching_scalar_words() {
        let mut f = MirFunc::new("literal");
        f.types = vec![Ty::I64, Ty::F64, Ty::Bool, Ty::HeapRef];
        let emit = |storage, elems: &[ValueId]| {
            array_call(&f, elems, storage, 1, |v| Ok(v.0.into()), &mut Vec::new(), 4)
        };
        let [word, float, flag, handle] = [ValueId(0), ValueId(1), ValueId(2), ValueId(3)];
        assert!(emit(1, &[word, float]).is_err());
        assert!(emit(1, &[flag]).is_err());
        assert!(emit(2, &[handle]).is_err());
        assert!(emit(3, &[float]).is_err());
        assert!(emit(5, &[word]).is_err());
        assert!(emit(257, &[word]).is_err());
        assert!(emit(1, &[handle]).is_err());
        assert!(emit(5, &[float]).is_ok());
    }

    #[test]
    fn word_cast_preserves_float_bits_before_integer_zero_test() {
        let mut f = MirFunc::new("bits");
        f.params.push(ValueId(0));
        f.types = vec![Ty::I64, Ty::F64, Ty::I64, Ty::Bool];
        f.ret_ty = Some(Ty::Bool);
        f.blocks[0].insts = vec![
            Inst::Cast { dest: ValueId(1), kind: Cast::Word, to: Ty::F64, src: ValueId(0) },
            Inst::Cast { dest: ValueId(2), kind: Cast::Word, to: Ty::I64, src: ValueId(1) },
            Inst::Unary { dest: ValueId(3), op: MirUnaryOp::Not, src: ValueId(2) },
        ];
        f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(3)), hi: None, more: vec![] });
        assert_eq!(encode(&f).unwrap(), [1, 4, BITCAST, 0, BITCAST, 1, TO_BOOL, 2, NOT, 3, RETURN, 4]);
    }

    #[test]
    fn large_joins_borrow_sorted_phis_and_index_only_unordered_inputs() {
        use compiler::native_mir::MirBlock;
        let mut f = MirFunc::new("large_join");
        let n = 4096;
        let join = BlockId(n);
        f.types = vec![Ty::Bool];
        f.params = vec![ValueId(0)];
        f.ret_ty = Some(Ty::I64);
        let mut inputs = Vec::new();
        for i in 0..n {
            let dest = ValueId(i + 1);
            inputs.push((BlockId(i), dest));
            f.types.push(Ty::I64);
            if i > 0 { f.blocks.push(MirBlock::new(BlockId(i))); }
            let b = &mut f.blocks[i as usize];
            b.insts.push(Inst::Const { dest, c: MirConst::I64(i as i64) });
            b.term = Some(if i + 1 == n {
                Terminator::Jump { dest: join }
            } else {
                Terminator::Br { cond: ValueId(0), taken: join, not_taken: BlockId(i + 1) }
            });
        }
        let mut exit = MirBlock::new(join);
        let (first, second) = (ValueId(n + 1), ValueId(n + 2));
        f.types.extend([Ty::I64, Ty::I64]);
        exit.insts.push(Inst::Phi { dest: first, ty: Ty::I64, args: inputs.clone() });
        inputs.reverse();
        exit.insts.push(Inst::Phi { dest: second, ty: Ty::I64, args: inputs });
        exit.term = Some(Terminator::Return { lo: Some(second), hi: None, more: vec![] });
        f.blocks.push(exit);
        f.verify().unwrap();
        let flow = analyze(&f, None, false).unwrap();
        assert_eq!(flow.reordered.len(), 1);
        assert!(flow.reordered.contains_key(&second));
        for i in 0..n {
            let mut args = Vec::new();
            edge_inputs(&f, &flow.live, &flow.reordered, BlockId(i), join, |v| {
                args.push(v);
                Ok(())
            }).unwrap();
            assert_eq!(args, [ValueId(i + 1); 2]);
        }
        assert!(edge_inputs(&f, &flow.live, &flow.reordered, join, join, |_| Ok(())).is_err());
    }

    #[test]
    fn loop_phi_keeps_its_borrow_role_on_the_backedge() {
        let mut f = MirFunc::new("loop_length");
        f.params = vec![ValueId(0), ValueId(1)];
        f.types = vec![Ty::Bool, Ty::HeapRef, Ty::HeapRef, Ty::I64];
        f.ret_ty = Some(Ty::I64);
        for id in 1..=2 {
            let mut b = f.blocks[0].clone();
            b.id = BlockId(id);
            f.blocks.push(b);
        }
        f.blocks[0].term = Some(Terminator::Jump { dest: BlockId(1) });
        f.blocks[1].insts.push(Inst::Phi {
            dest: ValueId(2), ty: Ty::HeapRef,
            args: vec![(BlockId(0), ValueId(1)), (BlockId(1), ValueId(2))],
        });
        f.blocks[1].term = Some(Terminator::Br {
            cond: ValueId(0), taken: BlockId(1), not_taken: BlockId(2),
        });
        f.blocks[2].insts.push(Inst::ArrayLen { dest: ValueId(3), array: ValueId(2) });
        f.blocks[2].term = Some(Terminator::Return { lo: Some(ValueId(3)), hi: None, more: vec![] });
        assert_eq!(encode(&f).unwrap(), [
            3, 0, JUMP, 1, 2, 1, 0,
            2, BORROW, 1, 0, BRANCH, 1, 1, 2, 0, 1, 2, 1, 0,
            1, BORROW, 1, CALL, 1, 1, 0, RETURN, 1,
        ]);
    }

    #[test]
    fn scalar_choices_use_one_record_and_keep_the_release_index() {
        let mut imports = Imports { cleanup_on_unwind: true, ..Default::default() };
        imports.hook("--release", "drop_owner").unwrap();
        for ty in [Ty::I64, Ty::Bool, Ty::F64] {
            let mut f = MirFunc::new("choose");
            f.params = vec![ValueId(0), ValueId(1), ValueId(2)];
            f.types = vec![Ty::Bool, ty, ty, ty];
            f.ret_ty = Some(ty);
            f.blocks[0].insts.push(Inst::Select {
                dest: ValueId(3), ty, cond: ValueId(0), then: ValueId(2), els: ValueId(1),
            });
            f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(3)), hi: None, more: vec![] });
            let body = NativeBody { name: "choose".into(), entry: None, mir: f };
            let g = Group::encode(&[body], true, true, &imports, "x86_64", false).unwrap();
            assert_eq!(g.words[2], 26);
            assert_ne!(g.words[3] & FEATURE_SELECT, 0);
            assert_eq!(g.words[7], 2);
            assert!(g.words.ends_with(&[1, 1, SELECT, 0, 2, 1, RETURN, 3]));
        }
    }

    #[test]
    fn only_callback_choices_split_mixed_blocks() {
        // Test the planner directly since current Coil emits callback phis.
        let mut f = MirFunc::new("mixed");
        f.params = (0..5).map(ValueId).collect();
        f.types = vec![Ty::Bool, Ty::HeapRef, Ty::HeapRef, Ty::I64, Ty::I64, Ty::HeapRef, Ty::I64];
        f.ret_ty = Some(Ty::I64);
        f.blocks[0].insts = vec![
            Inst::Select { dest: ValueId(5), ty: Ty::HeapRef, cond: ValueId(0), then: ValueId(1), els: ValueId(2) },
            Inst::Select { dest: ValueId(6), ty: Ty::I64, cond: ValueId(0), then: ValueId(3), els: ValueId(4) },
        ];
        f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(6)), hi: None, more: vec![] });
        let flow = analyze(&f, None, false).unwrap();
        assert_eq!(flow.starts, [0, 2]);
        assert_eq!(select_inputs(&f, f.entry, &flow.live, &flow.reordered).unwrap(), [vec![ValueId(0), ValueId(3), ValueId(4)]]);
    }

    #[test]
    fn scalar_select_has_no_continuation_parameter_limit() {
        for carried in [255, 256] {
            let mut f = MirFunc::new("pressure");
            f.params.push(ValueId(0));
            f.types.push(Ty::Bool);
            f.ret_ty = Some(Ty::I64);
            // More than 256 definitions, only a subset live after the select.
            for i in 1..=300 {
                f.types.push(Ty::I64);
                f.blocks[0].insts.push(Inst::Const { dest: ValueId(i), c: MirConst::I64(i.into()) });
            }
            f.types.push(Ty::I64);
            let mut acc = ValueId(301);
            f.blocks[0].insts.push(Inst::Select {
                dest: acc, ty: Ty::I64, cond: ValueId(0), then: ValueId(299), els: ValueId(300),
            });
            for i in 1..=carried {
                let dest = ValueId(301 + i);
                f.types.push(Ty::I64);
                f.blocks[0].insts.push(Inst::Bin {
                    dest, op: Bin::Xor, ty: Ty::I64, lhs: acc, rhs: ValueId(i),
                });
                acc = dest;
            }
            f.blocks[0].term = Some(Terminator::Return { lo: Some(acc), hi: None, more: vec![] });
            let words = encode(&f).unwrap();
            assert_eq!(words[0], 1);
            assert_eq!(&words[902..906], &[SELECT, 0, 299, 300]);
            assert_eq!(&words[words.len() - 2..], &[RETURN, i64::from(acc.0)]);
        }
    }
}
