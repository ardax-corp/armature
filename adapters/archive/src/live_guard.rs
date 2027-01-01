//! Predict checked integer failures using nontrapping wire operations.
//! Only checks in blocks reached by the actual arguments count. The real
//! helper is responsible for reporting the first failing operation.
use compiler::native_mir::{
    BlockId, MirBinOp as Bin, MirConst, MirFunc, MirInst as Inst, MirTy as Ty, MirUnaryOp,
    Terminator, ValueId,
};
use std::collections::HashMap;
use super::{BOOL_I32, ZEXT};

#[derive(Clone, Copy)]
enum Input {
    Slot(usize),
    Literal(i64),
    Flag(bool),
    // Computed by the original helper only. Never speculate floating-point
    // operations, even on paths that appear to return normally.
    Runtime,
}

struct Step {
    tag: i64,
    left: Input,
    right: Input,
    // None for raw operations, including synthetic path and phi masks.
    when: Option<Input>,
    used: bool,
}

pub(super) struct Guard {
    pub site: i64,
    steps: Vec<Step>,
}

struct Template {
    steps: Vec<Step>,
    site: Option<i64>,
    result: Input,
}

// A floating branch can hide which arm runs without hiding whether a
// later block runs. Track the open paths of each such branch until they
// all arrive at one block. An early return leaves its path open forever.
struct Split {
    active: Option<Input>,
    open: usize,
}

struct Builder<'a> {
    f: &'a MirFunc,
    children: &'a HashMap<u32, Template>,
    remaining: &'a mut Option<usize>,
    needs_result: bool,
    result: Option<Input>,
    values: Vec<Option<Input>>,
    steps: Vec<Step>,
    site: Option<i64>,
}

impl Builder<'_> {
    fn append(&mut self, tag: i64, left: Input, right: Input, when: Option<Input>) -> Input {
        let result = Input::Slot(self.f.params.len() + self.steps.len());
        self.steps.push(Step { tag, left, right, when, used: false });
        result
    }

    fn push(&mut self, tag: i64, left: Input, right: Input) -> Input {
        if matches!(left, Input::Runtime) || matches!(right, Input::Runtime) {
            return Input::Runtime;
        }
        self.append(tag, left, right, None)
    }

    // Check dependencies here and again when substituting actual arguments
    // into a child. Neither operands nor reachability may require replay.
    fn checked(&mut self, tag: i64, left: Input, right: Input, active: Input) -> Option<Input> {
        if matches!(left, Input::Runtime) || matches!(right, Input::Runtime)
            || matches!(active, Input::Runtime)
        {
            return None;
        }
        Some(self.append(tag, left, right, Some(active)))
    }

    fn and(&mut self, a: Input, b: Input) -> Input {
        match (a, b) {
            (Input::Flag(true), v) | (v, Input::Flag(true)) => v,
            (Input::Flag(false), _) | (_, Input::Flag(false)) => Input::Flag(false),
            _ => self.push(AND, a, b),
        }
    }

    fn get(&self, id: ValueId, ty: Ty) -> Option<Input> {
        if self.f.ty(id) != ty { return None; }
        self.values[id.index()]
    }

    // Bool stays normalized to I32 throughout the check. For I64, expand
    // the predicate to all bits before selecting a value.
    fn masked(&mut self, ty: Ty, flag: Input, value: Input) -> Option<Input> {
        match ty {
            Ty::F64 => Some(Input::Runtime),
            Ty::Bool => Some(self.and(flag, value)),
            Ty::I64 => Some(match flag {
                Input::Flag(true) => value,
                Input::Flag(false) => Input::Literal(0),
                _ => {
                    let bit = self.push(ZEXT, flag, flag);
                    let mask = self.push(SUB, Input::Literal(0), bit);
                    self.and(mask, value)
                }
            }),
            _ => None,
        }
    }

    // Every taken incoming edge has a one-bit flag. Exactly one is true
    // at a reached join, so OR the masked incoming values without branches.
    fn join(&mut self, block: BlockId, ty: Ty, args: &[(BlockId, ValueId)],
            edges: &HashMap<(BlockId, BlockId), Input>) -> Option<Input> {
        let mut result = None;
        for &(pred, v) in args {
            let flag = *edges.get(&(pred, block))?;
            let part = self.masked(ty, flag, self.get(v, ty)?)?;
            result = Some(match result {
                None => part,
                Some(prev) => self.push(OR, prev, part),
            });
        }
        result
    }

    // Substitute actual arguments and intermediate slots. Nested Bool
    // operands are already normalized, unlike external Bool arguments.
    fn call(&mut self, label: u32, args: &[ValueId], active: Input) -> Option<Input> {
        let child = self.children.get(&label)?;
        *self.remaining = self.remaining.take()?.checked_sub(child.steps.len());
        self.remaining.as_ref()?;
        let mut slots = Vec::with_capacity(args.len() + child.steps.len());
        for arg in args { slots.push(self.values[arg.index()]?); }
        let resolve = |v, slots: &[Input]| match v {
            Input::Slot(i) => slots[i],
            other => other,
        };
        self.site = self.site.or(child.site);
        for step in &child.steps {
            let left = resolve(step.left, &slots);
            let value = if step.tag == BOOL_I32 {
                left
            } else {
                let right = resolve(step.right, &slots);
                if let Some(flag) = step.when {
                    let when = self.and(active, resolve(flag, &slots));
                    self.checked(step.tag, left, right, when)?
                } else {
                    self.push(step.tag, left, right)
                }
            };
            slots.push(value);
        }
        Some(resolve(child.result, &slots))
    }

    fn numeric(&mut self, inst: &Inst) -> Option<Input> {
        use super::numeric::{Operation, decode};
        let (tag, lhs, rhs) = match decode(self.f, inst).ok()?? {
            Operation::Add(x, y) => (ADD, x, y),
            Operation::Sub(x, y) => (SUB, x, y),
            Operation::Mul(x, y) => (MUL, x, y),
            Operation::Sqrt(_) | Operation::Bits(_) | Operation::FromBits(_) => return Some(Input::Runtime),
            Operation::Neg(x) => {
                return Some(self.push(SUB, Input::Literal(0), self.get(x, Ty::I64)?));
            }
            Operation::Fits(x, y) => {
                let x = self.get(x, Ty::I64)?;
                let y = self.get(y, Ty::I64)?;
                let low = self.push(MUL, x, y);
                let high = self.push(SMUL_HIGH, x, y);
                let sign = self.push(ASHR, low, Input::Literal(63));
                // Guard predicates already use I32 for Bool. No TO_BOOL
                // conversion is needed here, even for a nested result.
                return Some(self.push(EQ, high, sign));
            }
        };
        Some(self.push(tag, self.get(lhs, Ty::I64)?, self.get(rhs, Ty::I64)?))
    }

    // Process exponent bits from high to low. Every intermediate is an
    // actual prefix power, so no unused square can cause a false failure.
    // For n >= 64, only -1, 0 and 1 can succeed. Replacing the high bits
    // with a single bit at 64 preserves nonzero exponents and parity.
    fn power(&mut self, base: Input, exponent: Input, active: Input, dest: ValueId) -> Option<Input> {
        let one = Input::Literal(1);
        if let Input::Literal(n) = exponent {
            if n == 0 { return Some(one); }
            if n == 1 { return Some(base); }
            self.site.get_or_insert(i64::from(dest.0));
            if n < 0 {
                self.checked(CHECK_NEGATIVE, exponent, exponent, active)?;
                return Some(one); // unreachable in the original helper
            }
            // Generate only the products needed by a literal exponent.
            let n = if n >= 64 { 64 | (n & 1) } else { n };
            let mut result = base;
            for bit in (0..n.ilog2()).rev() {
                result = self.checked(MUL, result, result, active)?;
                if n & (1 << bit) != 0 {
                    result = self.checked(MUL, result, base, active)?;
                }
            }
            return Some(result);
        }
        self.site.get_or_insert(i64::from(dest.0));
        self.checked(CHECK_NEGATIVE, exponent, exponent, active)?;
        // These bases cannot overflow. Often the only live operation
        // is the negative exponent test, so omit all product checks.
        match base {
            Input::Literal(1) => return Some(one),
            Input::Literal(0) => {
                let zero = self.push(EQ, exponent, Input::Literal(0));
                return Some(self.push(ZEXT, zero, zero));
            }
            Input::Literal(-1) => {
                let parity = self.push(AND, exponent, one);
                let twice = self.push(ADD, parity, parity);
                return Some(self.push(SUB, one, twice));
            }
            _ => {}
        }
        let large = self.push(UGE, exponent, Input::Literal(64));
        let delta = self.push(SUB, base, one);
        let seed = self.masked(Ty::I64, large, delta)?;
        let mut result = self.push(ADD, seed, one);
        for bit in (0..6).rev() {
            result = self.checked(MUL, result, result, active)?;
            // Choose base or 1 using total, wrapping integer operations.
            let shifted = if bit == 0 { exponent } else {
                self.push(ASHR, exponent, Input::Literal(bit))
            };
            let set = self.push(AND, shifted, one);
            let mask = self.push(SUB, Input::Literal(0), set);
            let selected = self.push(AND, delta, mask);
            let factor = self.push(ADD, selected, one);
            result = self.checked(MUL, result, factor, active)?;
        }
        Some(result)
    }

    fn block(&mut self, id: BlockId, active: Input,
             edges: &HashMap<(BlockId, BlockId), Input>) -> Option<()> {
        for op in &self.f.block(id).insts {
            let dest = op.dest();
            let ty = self.f.ty(dest);
            if self.values[dest.index()].is_some() { return None; }
            let value = match op {
                Inst::Const { c: MirConst::I64(n), .. } if ty == Ty::I64 => Input::Literal(*n),
                Inst::Const { c: MirConst::Bool(v), .. } if ty == Ty::Bool => Input::Flag(*v),
                Inst::Call { target, args, .. } => self.call(target.0, args, active)?,
                Inst::HostInvoke { .. } => self.numeric(op)?,
                Inst::Phi { ty: t, args, .. } if ty == *t => self.join(id, ty, args, edges)?,
                Inst::Cmp { op, ty: t, lhs, rhs, .. }
                    if ty == Ty::Bool && matches!(t, Ty::I64 | Ty::Bool) =>
                    self.push(super::compare(*t, *op).ok()?, self.get(*lhs, *t)?,
                              self.get(*rhs, *t)?),
                Inst::Bin { op, ty: Ty::Bool, lhs, rhs, .. } if ty == Ty::Bool => {
                    let x = self.get(*lhs, ty)?;
                    let y = self.get(*rhs, ty)?;
                    match op {
                        Bin::BitAnd => self.and(x, y),
                        Bin::BitOr => self.push(OR, x, y),
                        _ => return None,
                    }
                }
                Inst::Unary { op: MirUnaryOp::Not, src, .. } if ty == Ty::Bool => {
                    match self.f.ty(*src) {
                        Ty::Bool => self.push(XOR, self.get(*src, Ty::Bool)?, Input::Flag(true)),
                        Ty::I64 => self.push(EQ, self.get(*src, Ty::I64)?, Input::Literal(0)),
                        _ => return None,
                    }
                }
                Inst::Cast { kind: super::Cast::Word, src, to: Ty::I64, .. }
                    if ty == Ty::I64 && self.f.ty(*src) == Ty::Bool => {
                    let bit = self.get(*src, Ty::Bool)?;
                    self.push(ZEXT, bit, bit)
                }
                Inst::Select { cond, then, els, ty: t, .. } if ty == *t => {
                    let yes = self.get(*cond, Ty::Bool)?;
                    let no = self.push(XOR, yes, Input::Flag(true));
                    let a = self.masked(ty, yes, self.get(*then, ty)?)?;
                    let b = self.masked(ty, no, self.get(*els, ty)?)?;
                    self.push(OR, a, b)
                }
                Inst::Bin { op: Bin::Pow, ty: Ty::I64, lhs, rhs, .. } if ty == Ty::I64 => {
                    self.power(self.get(*lhs, ty)?, self.get(*rhs, ty)?, active, dest)?
                }
                Inst::Bin { op, ty: Ty::I64, lhs, rhs, .. } if ty == Ty::I64 => {
                    let tag = match op {
                        Bin::Add => ADD, Bin::Sub => SUB, Bin::Mul => MUL,
                        Bin::Shl => SHL, Bin::Shr => ASHR, Bin::Div => DIV, Bin::Rem => REM,
                        Bin::BitAnd => AND, Bin::BitOr => OR, Bin::Xor => XOR,
                        _ => return None,
                    };
                    let (x, y) = (self.get(*lhs, ty)?, self.get(*rhs, ty)?);
                    if matches!(tag, AND | OR | XOR) {
                        self.push(tag, x, y)
                    } else {
                        self.site.get_or_insert(i64::from(dest.0));
                        self.checked(tag, x, y, active)?
                    }
                }
                Inst::Unary { op: MirUnaryOp::Neg, src, .. } if ty == Ty::I64 => {
                    self.site.get_or_insert(i64::from(dest.0));
                    self.checked(SUB, Input::Literal(0), self.get(*src, ty)?, active)?
                }
                // Inline floating arithmetic, comparisons and conversions
                // can contribute to the real result without entering a guard.
                _ if super::live_calls::safe_inst(self.f, op) => Input::Runtime,
                _ => return None,
            };
            self.values[dest.index()] = Some(value);
        }
        Some(())
    }

    // Recover the predicate for reaching a block, independently of the
    // edge flags used to select values in that block.
    fn reach(&mut self, id: BlockId, incoming: &[BlockId],
             edges: &HashMap<(BlockId, BlockId), Input>, outgoing: &[Option<usize>],
             splits: &mut [Split]) -> Option<(Input, Option<usize>)> {
        let origin = |p: &BlockId| outgoing.get(p.index()).copied().flatten();
        let mut region = incoming.first().and_then(origin);
        for pred in incoming {
            let source = origin(pred);
            if source != region { region = None; }
            if let Some(i) = source {
                splits[i].open = splits[i].open.checked_sub(1)?;
            }
        }
        let mut mask = None;
        for &pred in incoming {
            let flag = match origin(&pred) {
                Some(i) if splits[i].open == 0 => {
                    // All paths arrived together. Count the original
                    // predicate once, keeping individual phi edges opaque.
                    region = None;
                    let Some(entry) = splits[i].active.take() else { continue };
                    entry
                }
                Some(i) => {
                    // A partial join with unrelated paths loses the
                    // proof. Keep an outstanding path for that exit.
                    if region.is_none() { splits[i].open += 1; }
                    Input::Runtime
                }
                None => *edges.get(&(pred, id))?,
            };
            mask = Some(match mask {
                None => flag,
                Some(prev) => self.push(OR, prev, flag),
            });
        }
        let active = mask.unwrap_or(Input::Flag(true));
        Some((active, region))
    }

    // Visit each reachable block once after all of its predecessors. This
    // handles nested joins without enumerating paths or trusting block IDs
    // to be topologically sorted. Unreachable blocks and cycles fail closed.
    fn walk(&mut self) -> Option<()> {
        let f = self.f;
        let mut edges = HashMap::new();
        if f.blocks.len() == 1 {
            self.block(f.entry, Input::Flag(true), &edges)?;
            return self.record_return(f.entry, Input::Flag(true));
        }
        let preds = f.preds();
        if !preds[0].is_empty() { return None; }
        let mut remaining: Vec<_> = preds.iter().map(Vec::len).collect();
        let mut ready = vec![f.entry];
        // Both successors of a split belong to the same region. Nested
        // branches add paths to that region, so storage stays linear.
        let mut outgoing = Vec::new();
        let mut splits = Vec::<Split>::new();
        let mut visited = 0;
        while let Some(id) = ready.pop() {
            visited += 1;
            let incoming = &preds[id.index()];
            let (active, mut region) = self.reach(id, incoming, &edges, &outgoing, &mut splits)?;
            self.block(id, active, &edges)?;
            let term = f.block(id).term.as_ref()?;
            let branch = matches!(term, Terminator::Br { .. });
            if let Some(i) = region {
                // A return counts as a path which can never rejoin.
                splits[i].open += if branch { 2 } else { 1 };
            } else if let Terminator::Br { cond, .. } = term {
                if !matches!(active, Input::Runtime) && matches!(self.get(*cond, Ty::Bool)?, Input::Runtime) {
                    region = Some(splits.len());
                    splits.push(Split { active: Some(active), open: 2 });
                }
            }
            // Integer-only helpers need no extra per-block allocation.
            if region.is_some() {
                if outgoing.is_empty() { outgoing.resize(f.blocks.len(), None); }
                outgoing[id.index()] = region;
            }
            let mut send = |to: BlockId, flag| {
                if edges.insert((id, to), flag).is_some() { return None; }
                let left = remaining.get_mut(to.index())?;
                *left = left.checked_sub(1)?;
                if *left == 0 { ready.push(to); }
                Some(())
            };
            match term {
                Terminator::Jump { dest } => send(*dest, active)?,
                Terminator::Br { cond, taken, not_taken } => {
                    let yes = self.and(active, self.get(*cond, Ty::Bool)?);
                    let no = self.push(XOR, active, yes);
                    send(*taken, yes)?;
                    send(*not_taken, no)?;
                }
                _ => self.record_return(id, active)?,
            }
        }
        (visited == f.blocks.len()).then_some(())
    }

    fn record_return(&mut self, id: BlockId, active: Input) -> Option<()> {
        let Terminator::Return { lo: Some(result), hi: None, more } = self.f.block(id).term.as_ref()?
            else { return None };
        let ty = self.f.ret_ty?;
        let value = self.get(*result, ty)?;
        // Only a nested call can feed the return value into another check.
        if !self.needs_result {
            self.result = Some(value);
            return more.is_empty().then_some(());
        }
        let part = self.masked(ty, active, value)?;
        self.result = Some(match self.result {
            None => part,
            Some(prev) => self.push(OR, prev, part),
        });
        more.is_empty().then_some(())
    }
}

fn template(f: &MirFunc, children: &HashMap<u32, Template>,
            remaining: &mut Option<usize>, needs_result: bool) -> Option<Template> {
    if f.entry.index() != 0 || f.blocks.is_empty() || !f.ret_ty.is_some_and(super::live_calls::scalar)
        || f.ret_hi_ty.is_some() || !f.ret_more_tys.is_empty()
        || f.cleanup.is_some() || !f.homes.is_empty() || f.home_base.is_some()
        || f.opaque_words || f.wait_owners.is_some() || f.emit_refusal.is_some()
    {
        return None;
    }
    let mut plan = Builder {
        f, children, remaining, needs_result, result: None,
        values: vec![None; f.types.len()], steps: Vec::new(), site: None,
    };
    for (i, &v) in f.params.iter().enumerate() {
        let arg = Input::Slot(i);
        plan.values[v.index()] = match f.ty(v) {
            Ty::I64 => Some(arg),
            Ty::Bool => Some(plan.push(BOOL_I32, arg, arg)),
            Ty::F64 => Some(Input::Runtime),
            _ => return None,
        };
    }
    plan.walk()?;
    Some(Template { steps: plan.steps, site: plan.site, result: plan.result? })
}

#[cfg(test)]
fn guard(f: &MirFunc) -> Option<Guard> {
    finish(f, template(f, &HashMap::new(), &mut Some(0), false)?)
}

pub(super) fn analyze(root: u32, bodies: &[super::NativeBody],
                      labels: &HashMap<u32, super::Callee>) -> Result<Option<Guard>, String> {
    // Bound total copying even for repeated diamonds in a small call graph.
    const MAX_COPIED_STEPS: usize = 65_536;
    let mut remaining = Some(MAX_COPIED_STEPS);
    let mut children = HashMap::new();
    let Some(order) = super::live_calls::checked_order(root, bodies, labels)? else {
        return Ok(None);
    };
    for label in order {
        let body = &bodies[labels[&label].index as usize];
        let plan = template(&body.mir, &children, &mut remaining, label != root).ok_or_else(|| {
            if remaining.is_none() {
                format!("{}: nested live owner checks exceed {MAX_COPIED_STEPS} copied steps", body.name)
            } else {
                format!("{}: live owner requires a nontrapping scalar helper or a supported check. \
                         Checked operands and branch conditions must be predictable from integers and Booleans",
                        body.name)
            }
        })?;
        if label == root { return Ok(finish(&body.mir, plan)); }
        children.insert(label, plan);
    }
    Err("missing root in live helper graph".into())
}

fn finish(f: &MirFunc, plan: Template) -> Option<Guard> {
    let site = plan.site?;
    // Keep every checked operation, but only the data and conditions its
    // predicate needs. The real helper computes the final return value.
    let mut steps = plan.steps;
    for i in (0..steps.len()).rev() {
        let s = &steps[i];
        if s.used || s.when.is_some() {
            for input in [Some(s.left), Some(s.right), s.when] {
                if let Some(Input::Slot(j)) = input && j >= f.params.len() {
                    steps[j - f.params.len()].used = true;
                }
            }
        }
    }
    Some(Guard { site, steps })
}

// Internal predicate only. Never emit a trapping power while holding a row.
const CHECK_NEGATIVE: i64 = -1;

// Wire tags from interface/typed.h. A comparison yields an I32 suitable
// for a branch. Bitwise operations also combine two such comparisons.
const CONST: i64 = 1;
const I64: i64 = 3;
const ADD: i64 = 20;
const SUB: i64 = 21;
const MUL: i64 = 22;
const EQ: i64 = 23;
const SLT: i64 = 24;
const AND: i64 = 25;
const OR: i64 = 26;
const XOR: i64 = 27;
const NE: i64 = 28;
const UGE: i64 = 35;
const SHL: i64 = 36;
const DIV: i64 = 41;
const REM: i64 = 43;
const ASHR: i64 = 37;
const SMUL_HIGH: i64 = 45;

impl Guard {
    // The final result is computed by the real helper. Reuse the vector
    // of caller arguments for earlier intermediate IDs during emission.
    pub fn scratch(&self) -> usize { self.steps.len() - 1 }

    pub fn emit(&self, out: &mut Vec<i64>, next: &mut i64, slots: &mut Vec<i64>) -> i64 {
        let mut emit = |tag, a, b| {
            let id = *next;
            out.extend([tag, a]);
            if !matches!(tag, ZEXT | BOOL_I32) { out.push(b); }
            *next += 1;
            id
        };
        let arguments = slots.len();
        let mut failed = None;
        for (pos, step) in self.steps.iter().enumerate() {
            if !step.used && step.when.is_none() {
                if pos < self.scratch() { slots.push(0); }
                continue;
            }
            let mut read = |v| match v {
                Input::Slot(i) => slots[i],
                Input::Runtime => unreachable!("runtime value in integer guard"),
                Input::Literal(n) => emit(CONST, I64, n),
                Input::Flag(v) => emit(CONST, 2, i64::from(v)),
            };
            let Some(active) = step.when else {
                let x = read(step.left);
                let y = if matches!(step.tag, ZEXT | BOOL_I32) { x } else { read(step.right) };
                slots.push(emit(step.tag, x, y));
                continue;
            };
            let mask = if matches!(active, Input::Flag(true)) { None } else { Some(read(active)) };
            // A constant offset needs one comparison. A wider delta
            // allows subtraction of MIN during compilation.
            let offset = match (step.tag, step.left, step.right) {
                (ADD, Input::Slot(i), Input::Literal(n))
                | (ADD, Input::Literal(n), Input::Slot(i)) => Some((i, i128::from(n))),
                (SUB, Input::Slot(i), Input::Literal(n)) => Some((i, -i128::from(n))),
                _ => None,
            };
            // Raw wire arithmetic is total, including division by zero and
            // masked shifts. After any failure the accumulated flag stays
            // true regardless of all later intermediate values.
            let product = step.tag == MUL;
            let sum = matches!(step.tag, ADD | SUB) && offset.is_none()
                && !matches!((step.tag, step.left), (SUB, Input::Literal(0)));
            let compute = step.used || product || sum;
            let x = if compute || step.tag == DIV { read(step.left) } else { 0 };
            let y = if compute || offset.is_none() { read(step.right) } else { 0 };
            let value = if compute { emit(step.tag, x, y) } else { 0 };
            // An unread result never needs a slot on the wire. Keep
            // positional indexing for the remaining intermediate results.
            if pos < self.scratch() { slots.push(value); }
            let bit = if let Some((i, delta)) = offset {
                let input = slots[i];
                if delta >= 0 {
                    let max = emit(CONST, I64, (i128::from(i64::MAX) - delta) as i64);
                    emit(SLT, max, input)
                } else {
                    let min = emit(CONST, I64, (i128::from(i64::MIN) - delta) as i64);
                    emit(SLT, input, min)
                }
            } else {
                match step.tag {
                    CHECK_NEGATIVE => {
                        let zero = emit(CONST, I64, 0);
                        emit(SLT, y, zero)
                    }
                    SHL | ASHR => {
                        let width = emit(CONST, I64, 64);
                        emit(UGE, y, width)
                    }
                    REM => {
                        let zero = emit(CONST, I64, 0);
                        emit(EQ, y, zero)
                    }
                    DIV => {
                        let zero = emit(CONST, I64, 0);
                        let empty = emit(EQ, y, zero);
                        let min = emit(CONST, I64, i64::MIN);
                        let neg = emit(CONST, I64, -1);
                        let low = emit(EQ, x, min);
                        let minus_one = emit(EQ, y, neg);
                        let overflow = emit(AND, low, minus_one);
                        emit(OR, empty, overflow)
                    }
                    MUL => {
                        let bits = emit(CONST, I64, 63);
                        let sign = emit(ASHR, value, bits);
                        let high = emit(SMUL_HIGH, x, y);
                        emit(NE, high, sign)
                    }
                    SUB if !sum => {
                        let min = emit(CONST, I64, i64::MIN);
                        emit(EQ, y, min)
                    }
                    ADD | SUB => {
                        let changed = emit(XOR, x, value);
                        let other = emit(XOR, y, if step.tag == ADD { value } else { x });
                        let both = emit(AND, changed, other);
                        let zero = emit(CONST, I64, 0);
                        emit(SLT, both, zero)
                    }
                    _ => unreachable!(),
                }
            };
            let bit = match mask { Some(m) => emit(AND, m, bit), None => bit };
            failed = Some(match failed {
                None => bit,
                Some(previous) => emit(OR, previous, bit),
            });
        }
        slots.truncate(arguments);
        failed.expect("guard contains a checked operation")
    }
}

#[cfg(test)]
#[path = "live_mixed_tests.rs"]
mod mixed_tests;

#[cfg(test)]
#[path = "live_guard_tests.rs"]
mod sequence_tests;

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::{Label, ValueId};

    fn binary(op: Bin) -> MirFunc {
        let mut f = MirFunc::new("helper");
        f.params = vec![ValueId(1), ValueId(0)];
        f.types = vec![Ty::I64; 3];
        f.ret_ty = Some(Ty::I64);
        f.blocks[0].insts.push(Inst::Bin {
            dest: ValueId(2), op, ty: Ty::I64, lhs: ValueId(1), rhs: ValueId(0),
        });
        f.blocks[0].term = Some(Terminator::Return {
            lo: Some(ValueId(2)), hi: None, more: vec![],
        });
        f
    }

    use super::sequence_tests::fails;

    #[test]
    fn failure_bits_match_checked_arithmetic() {
        let values = [
            i64::MIN, i64::MIN + 1, -3037000500, -64, -2, -1, 0, 1, 2, 63, 64, 65,
            3037000499, 3037000500, i64::MAX - 1, i64::MAX,
        ];
        for op in [Bin::Add, Bin::Sub, Bin::Mul, Bin::Shl, Bin::Shr, Bin::Div, Bin::Rem] {
            let f = binary(op);
            f.verify().unwrap();
            let g = guard(&f).unwrap();
            assert_eq!(g.site, 2);
            for x in values {
                for y in values {
                    let expected = match op {
                        Bin::Add => x.checked_add(y).is_none(),
                        Bin::Sub => x.checked_sub(y).is_none(),
                        Bin::Mul => x.checked_mul(y).is_none(),
                        Bin::Shl | Bin::Shr => !(0..64).contains(&y),
                        Bin::Div => x.checked_div(y).is_none(),
                        Bin::Rem => y == 0,
                        _ => unreachable!(),
                    };
                    assert_eq!(fails(&g, x, y), expected, "{x} {op:?} {y}");
                }
            }
        }
    }

    #[test]
    fn constant_offsets_use_one_comparison() {
        for op in [Bin::Add, Bin::Sub] {
            for n in [i64::MIN, -2, -1, 0, 1, 2, i64::MAX] {
                let mut f = binary(op);
                let dest = f.params.pop().unwrap();
                f.blocks[0].insts.insert(0, Inst::Const { dest, c: MirConst::I64(n) });
                let g = guard(&f).unwrap();
                let mut words = Vec::new();
                let mut next = 1;
                g.emit(&mut words, &mut next, &mut vec![0]);
                assert_eq!(next, 3);
                for x in [i64::MIN, i64::MIN + 1, -2, -1, 0, 1, 2, i64::MAX - 1, i64::MAX] {
                    let result = if op == Bin::Add { x.checked_add(n) } else { x.checked_sub(n) };
                    assert_eq!(fails(&g, x, 0), result.is_none(), "{x} {op:?} {n}");
                }
            }
        }
    }

    #[test]
    fn literals_on_either_side_and_unary_negation() {
        for (pos, n) in [(0, i64::MIN), (1, -1)] {
            let mut f = binary(Bin::Div);
            let dest = f.params.remove(pos);
            f.blocks[0].insts.insert(0, Inst::Const { dest, c: MirConst::I64(n) });
            f.verify().unwrap();
            let g = guard(&f).unwrap();
            assert!(fails(&g, if pos == 0 { -1 } else { i64::MIN }, 17));
            assert!(!fails(&g, 1, 17));
        }
        let mut f = binary(Bin::Sub);
        f.blocks[0].insts[0] = Inst::Unary {
            dest: ValueId(2), op: MirUnaryOp::Neg, src: ValueId(1),
        };
        let g = guard(&f).unwrap();
        assert!(fails(&g, i64::MIN, 0));
        assert!(!fails(&g, i64::MIN + 1, 0));
    }

    #[test]
    fn reject_other_operations_hidden_effects_and_nonlocal_inputs() {
        assert!(guard(&binary(Bin::Xor)).is_none());
        let mut f = binary(Bin::Add);
        f.types.push(Ty::I64);
        for inst in [
            Inst::Call { dest: ValueId(3), target: Label(4), args: vec![], dest_hi: None, dest_more: vec![] },
            Inst::Bin { dest: ValueId(3), op: Bin::Pow, ty: Ty::F64, lhs: ValueId(0), rhs: ValueId(1) },
        ] {
            f.blocks[0].insts.insert(0, inst);
            assert!(guard(&f).is_none());
            f.blocks[0].insts.remove(0);
        }
        f.params.pop();
        assert!(guard(&f).is_none());
        f.params.push(ValueId(0));
        f.types[0] = Ty::HeapRef;
        assert!(guard(&f).is_none());
        f.types[0] = Ty::I64;
        f.cleanup = Some(Box::new(MirFunc::new("cleanup")));
        assert!(guard(&f).is_none());
    }
}
