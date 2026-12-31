//! Capture-free function values can be represented by an embedding-defined
//! token. Only erase the compiler's private, balanced root bookkeeping.
use super::{callbacks, Cast, Inst, MirAllocKind, MirConst, MirFunc, NativeBody, Ty, ValueId};
use std::collections::{HashMap, HashSet};

#[derive(Clone, Copy)]
struct Token {
    handle: i64,
    dispatcher: usize,
}

#[derive(Default)]
pub(super) struct Functions {
    entries: Vec<(String, Token)>,
    handles: HashSet<(usize, i64)>,
}

#[derive(Default)]
pub(super) struct Plan {
    roots: HashMap<(usize, ValueId), Token>,
    skipped: HashMap<usize, HashSet<ValueId>>,
}

impl Plan {
    pub(super) fn dispatcher(&self, body: usize, v: ValueId) -> Option<usize> {
        self.roots.get(&(body, v)).map(|t| t.dispatcher)
    }

    pub(super) fn handle(&self, body: usize, v: ValueId) -> Option<i64> {
        self.roots.get(&(body, v)).map(|t| t.handle)
    }

    pub(super) fn skip(&self, body: usize, v: ValueId) -> bool {
        self.skipped.get(&body).is_some_and(|set| set.contains(&v))
    }

    pub(super) fn has_cleanup(&self, body: usize) -> bool {
        self.skipped.contains_key(&body)
    }
}

impl Functions {
    pub(super) fn add(&mut self, target: &str, handle: &str, dispatcher: usize) -> Result<(), String> {
        let handle = handle.parse::<i64>().map_err(|_| "invalid function handle")?;
        if !self.handles.insert((dispatcher, handle)) {
            return Err("duplicate function handle in dispatcher".into());
        }
        self.entries.push((target.into(), Token { handle, dispatcher }));
        Ok(())
    }

    pub(super) fn plan(&self, bodies: &[NativeBody], bindings: &callbacks::Bindings)
        -> Result<Plan, String>
    {
        let mut plan = Plan::default();
        let mut targets = HashMap::new();
        if !self.entries.is_empty() {
            let mut names = HashMap::new();
            let mut labels = HashMap::new();
            for body in bodies {
                if let Some(label) = body.entry {
                    names.entry(&*body.name).and_modify(|v| *v = None).or_insert(Some(label.0));
                    labels.insert(label.0, &body.mir);
                }
            }
            for (name, token) in &self.entries {
                let label = match name.strip_prefix('@') {
                    Some(key) => names.get(key).copied().flatten(),
                    None => name.parse().ok(),
                }.ok_or_else(|| format!("unknown function target {name}"))?;
                let f = labels.get(&label).ok_or_else(|| format!("unknown function target {name}"))?;
                if targets.insert(label, (*token, f.params.len(), false)).is_some() {
                    return Err(format!("duplicate function target {name}"));
                }
                bindings.check_target(token.dispatcher, f)
                    .map_err(|_| format!("function signature mismatch for {name}"))?;
            }
        }
        for (i, body) in bodies.iter().enumerate() {
            let f = &body.mir;
            let mut has_functions = false;
            for op in f.blocks.iter().flat_map(|b| &b.insts) {
                let Inst::Alloc { dest, kind: MirAllocKind::Fn { target, operand, mask }, elems, kinds } = op
                    else { continue };
                let (token, n, used) = targets.get_mut(&target.0)
                    .ok_or_else(|| format!("unbound function target {}", target.0))?;
                if f.ty(*dest) != Ty::HeapRef || *operand as usize != *n << 16
                    || *mask != 0 || !elems.is_empty() || *kinds != 0
                {
                    return Err("expected a capture-free function with matching arity".into());
                }
                *used = true;
                plan.roots.insert((i, *dest), *token);
                has_functions = true;
            }
            if has_functions && (!f.homes.is_empty() || f.cleanup.is_some()) {
                let skipped = cleanup(f)?;
                plan.skipped.insert(i, skipped);
            }
        }
        if targets.values().any(|(_, _, used)| !used) {
            return Err("unused function target".into());
        }
        Ok(plan)
    }
}

// Recognize the complete same-block lifetime of each counted function
// root, including the exception pad. No saved bits or unit tokens may
// flow into executable code. Every remaining use is checked by callbacks.
fn cleanup(f: &MirFunc) -> Result<HashSet<ValueId>, String> {
    let bad = "unsupported function root cleanup";
    let mut homes = HashSet::new();
    let mut skipped = HashSet::new();
    let mut live = HashMap::new();
    for block in &f.blocks {
        let mut ops = block.insts.as_slice();
        while let [_, rest @ ..] = ops {
            match ops {
                [Inst::Alloc { dest, kind: MirAllocKind::Fn { .. }, .. },
                 Inst::RcInc { src, guard: None, .. },
                 Inst::Cast { dest: bits, kind: Cast::Word, src: root, to: Ty::I64 },
                 Inst::HomeStore { home, value, .. }, tail @ ..] => {
                    if src != dest || root != dest || bits != value || !homes.insert(*home) {
                        return Err(bad.into());
                    }
                    live.insert(*home, *dest);
                    skipped.extend(ops[1..4].iter().map(Inst::dest));
                    ops = tail;
                }
                [Inst::Const { dest, c: MirConst::I64(0) },
                 Inst::HomeStore { home, value, .. },
                 Inst::RcDec { src, guard: None, .. }, tail @ ..] => {
                    if dest != value || live.remove(home) != Some(*src) { return Err(bad.into()); }
                    skipped.extend(ops[..3].iter().map(Inst::dest));
                    ops = tail;
                }
                [Inst::Alloc { kind: MirAllocKind::Fn { .. }, .. } | Inst::HomeLoad { .. }
                 | Inst::HomeStore { .. } | Inst::RcInc { .. } | Inst::RcDec { .. }, ..] => {
                    return Err(bad.into());
                }
                _ => ops = rest,
            }
        }
        if !live.is_empty() { return Err(bad.into()); }
    }
    crate::cleanup::verify_cleanup(f, homes)?;
    for b in &f.blocks {
        for op in &b.insts {
            if !skipped.contains(&op.dest()) && op.operands().iter().any(|v| skipped.contains(v)) {
                return Err(bad.into());
            }
        }
        if b.term.as_ref().is_some_and(|term| term.uses().any(|v| skipped.contains(&v))) {
            return Err(bad.into());
        }
    }
    Ok(skipped)
}

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::{Label, Terminator};

    fn counted() -> MirFunc {
        let mut f = MirFunc::new("one");
        f.ret_ty = Some(Ty::I64);
        f.types = vec![Ty::HeapRef, Ty::Bool, Ty::I64, Ty::Bool, Ty::I64, Ty::I64, Ty::Bool, Ty::Bool];
        f.homes.push(Ty::I64);
        f.cleanup = Some(crate::cleanup::single_drop());
        f.blocks[0].insts = vec![
            Inst::Alloc { dest: ValueId(0), kind: MirAllocKind::Fn {
                target: Label(42), operand: 0, mask: 0,
            }, elems: vec![], kinds: 0 },
            Inst::RcInc { dest: ValueId(1), src: ValueId(0), guard: None },
            Inst::Cast { dest: ValueId(2), kind: Cast::Word, src: ValueId(0), to: Ty::I64 },
            Inst::HomeStore { dest: ValueId(3), home: 0, value: ValueId(2) },
            Inst::CallIndirect { dest: ValueId(4), callee: ValueId(0), args: vec![], pair: None, dicts: 0 },
            Inst::Const { dest: ValueId(5), c: MirConst::I64(0) },
            Inst::HomeStore { dest: ValueId(6), home: 0, value: ValueId(5) },
            Inst::RcDec { dest: ValueId(7), src: ValueId(0), guard: None },
        ];
        f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(4)), hi: None, more: vec![] });
        f
    }

    #[test]
    fn named_roots_require_a_matching_capture_free_target() {
        let mut target = MirFunc::new("zero");
        target.ret_ty = Some(Ty::I64);
        let mut bodies = [
            NativeBody { name: "zero".into(), entry: Some(Label(42)), mir: target },
            NativeBody { name: "one".into(), entry: None, mir: counted() },
        ];
        let mut bindings = callbacks::Bindings::default();
        let symbol = bindings.dispatcher("invoke", "i64,i64").unwrap();
        let mut names = Functions::default();
        names.add("@zero", "-9223372036854775808", symbol).unwrap();
        let plan = names.plan(&bodies, &bindings).unwrap();
        assert_eq!(plan.handle(1, ValueId(0)), Some(i64::MIN));
        assert!(plan.skip(1, ValueId(7)));
        let mut labels = Functions::default();
        labels.add("42", "0", symbol).unwrap();
        assert_eq!(labels.plan(&bodies, &bindings).unwrap().handle(1, ValueId(0)), Some(0));
        labels.add("@zero", "1", symbol).unwrap();
        assert!(labels.plan(&bodies, &bindings).is_err());
        for (operand, mask, elems, kinds) in [
            (1 << 16, 0, vec![], 0), (1, 0, vec![], 0), (0, 1, vec![], 0),
            (0, 0, vec![ValueId(4)], 0), (0, 0, vec![], 1),
        ] {
            bodies[1].mir.blocks[0].insts[0] = Inst::Alloc {
                dest: ValueId(0), kind: MirAllocKind::Fn { target: Label(42), operand, mask },
                elems, kinds,
            };
            assert!(names.plan(&bodies, &bindings).is_err());
        }
    }

    #[test]
    fn only_erase_private_balanced_roots() {
        let mut f = counted();
        assert_eq!(cleanup(&f).unwrap(), HashSet::from([1, 2, 3, 5, 6, 7].map(ValueId)));
        for (i, op) in [
            (1, Inst::RcInc { dest: ValueId(1), src: ValueId(4), guard: None }),
            (3, Inst::HomeStore { dest: ValueId(3), home: 1, value: ValueId(2) }),
            (5, Inst::Const { dest: ValueId(5), c: MirConst::I64(1) }),
            (6, Inst::HomeStore { dest: ValueId(6), home: 0, value: ValueId(2) }),
            (7, Inst::RcDec { dest: ValueId(7), src: ValueId(4), guard: None }),
            (4, Inst::CallIndirect { dest: ValueId(4), callee: ValueId(0),
                                    args: vec![ValueId(2)], pair: None, dicts: 0 }),
        ] {
            let old = std::mem::replace(&mut f.blocks[0].insts[i], op);
            assert!(cleanup(&f).is_err());
            f.blocks[0].insts[i] = old;
        }
        f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(2)), hi: None, more: vec![] });
        assert!(cleanup(&f).is_err());
        let mut f = counted();
        f.cleanup.as_mut().unwrap().blocks[0].insts.pop();
        assert!(cleanup(&f).is_err());
    }
}
