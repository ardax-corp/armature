//! Encode scalar environments using ordinary typed slots, loads and calls.
//! The planner has proved that every borrowed address stays in its frame.
use super::{callbacks, named, scalar, Group, ValueId, CALL, CONST, RETURN, SLOT,
            STORE, SWITCH, TRAP, FEATURE_MEMORY, FEATURE_SLOTS, FEATURE_SWITCH};

const LOAD: i64 = 90;
const EQ: i64 = 23;

// Small groups use fewer instructions as direct tests. A switch
// subtree also needs one parameter for the selector in addition to
// the dispatcher arguments. Reload the tag when all 256 slots are full.
fn use_switch(cases: usize, params: usize) -> bool {
    cases >= super::switches::MIN_CASES && params < 256
}

#[derive(Default)]
pub(super) struct Dispatchers {
    // Each binding is either a generated definition or a C import.
    functions: Vec<usize>,
    members: Vec<Vec<usize>>,
    pub tags: Vec<Option<i64>>,
}

impl Dispatchers {
    // Definitions precede every import, including the optional trap reporter.
    pub fn declare(group: &mut Group, bindings: &callbacks::Bindings, plan: &named::Plan)
        -> Result<Self, String>
    {
        let mut result = Self {
            functions: vec![0; bindings.len()],
            members: vec![Vec::new(); bindings.len()],
            tags: vec![None; plan.captures.len()],
        };
        for (index, capture) in plan.captures.iter().enumerate() {
            result.members[capture.dispatcher].push(index);
        }
        for (id, members) in result.members.iter().enumerate() {
            if members.is_empty() { continue; }
            let (symbol, ret, params) = bindings.signature(id);
            result.functions[id] = group.words[5] as usize;
            group.words[5] += 1;
            group.generated.push(symbol.to_owned());
            group.words[3] |= FEATURE_MEMORY | FEATURE_SLOTS;
            group.words.extend([scalar(ret)?, params.len() as i64]);
            for &ty in params { group.words.push(scalar(ty)?); }
            if members.len() > 1 {
                if use_switch(members.len(), params.len()) { group.words[3] |= FEATURE_SWITCH; }
                for (tag, &index) in members.iter().enumerate() {
                    result.tags[index] = Some(tag as i64);
                }
            }
        }
        Ok(result)
    }

    pub fn bind(&mut self, group: &mut Group, bindings: &callbacks::Bindings,
                calls: &mut callbacks::Plan) -> Result<(), String> {
        for (id, members) in self.members.iter().enumerate() {
            if !members.is_empty() { continue; }
            let (symbol, ret, params) = bindings.signature(id);
            let args = params.iter().copied().map(scalar).collect::<Result<Vec<_>, _>>()?;
            self.functions[id] = group.import(symbol, scalar(ret)?, &args)? as usize;
        }
        for slot in calls.values_mut() { *slot = self.functions[*slot]; }
        Ok(())
    }

    pub fn emit(&self, group: &mut Group, bindings: &callbacks::Bindings, plan: &named::Plan, lines: bool)
        -> Result<(), String>
    {
        let out = &mut group.words;
        for (id, members) in self.members.iter().enumerate() {
            if members.is_empty() { continue; }
            let (_, _, params) = bindings.signature(id);
            let n = params.len() as i64;
            let shared = members.len() > 1;
            if shared && !use_switch(members.len(), params.len()) {
                let count = members.len() as i64;
                out.push(2 * count + 1);
                for tag in 0..count {
                    if tag > 0 {
                        out.push(n);
                        for &ty in params { out.push(scalar(ty)?); }
                    }
                    out.extend([3, LOAD, 3, 0, 0, CONST, 3, tag, EQ, n, n + 1,
                                super::BRANCH, n + 2, count + tag, n]);
                    out.extend(0..n);
                    if tag + 1 < count {
                        out.extend([tag + 1, n]);
                        out.extend(0..n);
                    } else {
                        out.extend([2 * count, 1, n]);
                    }
                }
            } else if shared {
                // A failed tag check must never touch a layout-specific field.
                let count = members.len() as i64;
                out.extend([count + 2, 1, LOAD, 3, 0, 0, SWITCH, n, count,
                            count + 1, 1, n]);
                for tag in 0..count {
                    out.extend([tag, tag + 1, n]);
                    out.extend(0..n);
                }
            } else {
                out.push(1);
            }
            for &index in members {
                let capture = &plan.captures[index];
                if shared {
                    out.push(n);
                    for &ty in params { out.push(scalar(ty)?); }
                }
                let fields = capture.fields.len() as i64;
                out.push(fields + 1);
                for (i, &ty) in capture.fields.iter().enumerate() {
                    out.extend([LOAD, scalar(ty)?, 0, (i as i64 + i64::from(shared)) * 8]);
                }
                if lines {
                    group.dispatch_sites.push((self.functions[id], capture.target, out.len() as i64));
                }
                out.extend([CALL, capture.target as i64, fields + n - 1]);
                out.extend(n..n + fields);
                out.extend(1..n);
                out.extend([RETURN, n + fields]);
            }
            if shared { out.extend([1, 3, 0, TRAP, 0, 0]); }
        }
        Ok(())
    }
}

// A one-step factory loop can exchange the previous and spare addresses
// directly. The capture index determines the spare buffer capacity.
pub(super) struct Swap {
    pub previous: ValueId,
    pub step: usize,
}

// With d live snapshots a new construction needs one extra cell. Each
// backedge drops the oldest snapshot, so the next cell in cyclic order
// is always free. The cursor is private SSA state, never a user pointer.
pub(super) struct Ring {
    pub allocation: ValueId,
    pub depth: i64,
    pub swap: Option<Swap>,
}

impl Ring {
    pub(super) fn address(&self, out: &mut Vec<i64>, next: &mut i64, stride: i64, cursor: &mut Option<i64>)
        -> Result<i64, String>
    {
        let offset = cursor.ok_or("missing environment cursor")?;
        let start = *next;
        const ADD: i64 = 20;
        const SUB: i64 = 21;
        const MUL: i64 = 22;
        const NE: i64 = 28;
        out.extend([SLOT, stride * (self.depth + 1), 8, ADD, start, offset, CONST, 3, stride]);
        if self.depth == 1 {
            // Alternate offsets 0 and stride.
            out.extend([SUB, start + 2, offset]);
            *next += 4;
        } else {
            // (offset + stride) * (offset != last)
            out.extend([CONST, 3, stride * self.depth, NE, offset, start + 3,
                        super::ZEXT, start + 4,
                        ADD, offset, start + 2, MUL, start + 6, start + 5]);
            *next += 8;
        }
        *cursor = Some(*next - 1);
        Ok(start + 1)
    }
}

pub(super) enum Storage<'a> {
    Local,
    Caller(i64),
    Rotating(&'a Ring, &'a mut Option<i64>),
}

pub(super) fn size(tag: Option<i64>, fields: usize) -> i64 {
    (i64::from(tag.is_some()) + fields as i64) * 8
}

pub(super) fn snapshot(
    out: &mut Vec<i64>, next: &mut i64, tag: Option<i64>, elems: &[ValueId],
    id: impl Fn(&ValueId) -> Result<i64, String>,
    storage: Storage<'_>,
) -> Result<i64, String> {
    let base = i64::from(tag.is_some());
    let stride = size(tag, elems.len());
    let address = match storage {
        Storage::Caller(address) => address,
        Storage::Rotating(ring, cursor) => ring.address(out, next, stride, cursor)?,
        Storage::Local => {
            out.extend([SLOT, stride, 8]);
            *next += 1;
            *next - 1
        }
    };
    if let Some(tag) = tag {
        out.extend([CONST, 3, tag, STORE, address, 0, *next]);
        *next += 2;
    }
    for (i, v) in elems.iter().enumerate() {
        out.extend([STORE, address, (base + i as i64) * 8, id(v)?]);
        *next += 1;
    }
    Ok(address)
}
