//! Function values are embedding-defined tokens or borrowed stack environments.
//! Only erase the compiler's private, balanced root bookkeeping.
use super::{callbacks, Cast, Inst, MirAllocKind, MirConst, MirFunc, NativeBody, Ty, ValueId};
use std::collections::{HashMap, HashSet};

#[derive(Clone, Copy)]
enum Binding {
    Token(i64),
    Capture,
    Factory,
    InParent { all: bool },
}

#[derive(Default)]
pub(super) struct Functions {
    entries: Vec<(String, usize, Binding)>,
    handles: HashSet<(usize, i64)>,
}

pub(super) struct Capture {
    pub(super) dispatcher: usize,
    pub(super) target: usize,
    pub(super) fields: Vec<Ty>,
}

#[derive(Clone, Copy)]
enum Root {
    Token { dispatcher: usize, handle: i64 },
    Environment(usize),
}

#[derive(Default)]
pub(super) struct Plan {
    // Largest possible capture for each factory. Every alternative shares
    // the dispatcher, so all alternatives have the same tag overhead.
    pub(super) factories: HashMap<usize, usize>,
    pub(super) rings: HashMap<usize, super::environments::Ring>,
    pub(super) captures: Vec<Capture>,
    roots: HashMap<(usize, ValueId), Root>,
    skipped: HashMap<usize, HashSet<ValueId>>,
}

impl Plan {
    pub(super) fn dispatcher(&self, body: usize, v: ValueId) -> Option<usize> {
        Some(match *self.roots.get(&(body, v))? {
            Root::Token { dispatcher, .. } => dispatcher,
            Root::Environment(id) => self.captures[id].dispatcher,
        })
    }

    pub(super) fn handle(&self, body: usize, v: ValueId) -> Option<i64> {
        match *self.roots.get(&(body, v))? {
            Root::Token { handle, .. } => Some(handle),
            _ => None,
        }
    }

    pub(super) fn capture(&self, body: usize, v: ValueId) -> Option<usize> {
        match *self.roots.get(&(body, v))? {
            Root::Environment(id) => Some(id),
            _ => None,
        }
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
        self.entries.push((target.into(), dispatcher, Binding::Token(handle)));
        Ok(())
    }

    pub(super) fn add_capture(&mut self, target: &str, by_parent: bool, dispatcher: usize)
        -> Result<(), String>
    {
        if by_parent { return self.add_parent(target, dispatcher, false); }
        if let Some(name) = target.strip_prefix('@') {
            if name.is_empty() { return Err("unknown capture target @".into()); }
            self.entries.push((target.into(), dispatcher, Binding::Capture));
        } else {
            if target.split(',').any(|s| s.parse::<u32>().is_err()) {
                return Err(format!("unknown capture target {target}"));
            }
            self.entries.extend(target.split(',').map(|s| (s.into(), dispatcher, Binding::Capture)));
        }
        Ok(())
    }

    pub(super) fn add_factory(&mut self, name: &str, dispatcher: usize) -> Result<(), String> {
        if name.is_empty() || name.starts_with("--") {
            return Err("invalid factory name".into());
        }
        self.entries.push((name.into(), dispatcher, Binding::Factory));
        Ok(())
    }

    pub(super) fn add_all(&mut self, parent: &str, dispatcher: usize) -> Result<(), String> {
        self.add_parent(parent, dispatcher, true)
    }

    fn add_parent(&mut self, parent: &str, dispatcher: usize, all: bool) -> Result<(), String> {
        if parent.is_empty() || parent.starts_with("--") {
            return Err("invalid capture parent".into());
        }
        self.entries.push((parent.into(), dispatcher, Binding::InParent { all }));
        Ok(())
    }

    pub(super) fn plan(&self, bodies: &[NativeBody], bindings: &callbacks::Bindings)
        -> Result<Plan, String>
    {
        let mut plan = Plan::default();
        let mut targets = HashMap::new();
        let mut factory_labels = HashMap::new();
        let mut factories = HashMap::new();
        if !self.entries.is_empty() {
            let mut names = HashMap::new();
            let mut labels = HashMap::new();
            for (i, body) in bodies.iter().enumerate() {
                names.entry(&*body.name).and_modify(|v| *v = None).or_insert(Some(i));
                if let Some(label) = body.entry {
                    if labels.insert(label.0, i).is_some() {
                        return Err(format!("ambiguous function target {}", label.0));
                    }
                }
            }
            let mut environments = HashMap::new();
            for (name, dispatcher, binding) in &self.entries {
                let dispatcher = *dispatcher;
                let captured = !matches!(binding, Binding::Token(_));
                if dispatcher >= bindings.len() { return Err("unknown callback dispatcher".into()); }
                if environments.insert(dispatcher, captured).is_some_and(|prev| prev != captured) {
                    return Err("cannot mix function handles and captures in one dispatcher".into());
                }
                let kind = if captured { "capture" } else { "function" };
                let unknown = || format!("unknown {kind} target {name}");
                let mut bind = |label| -> Result<(), String> {
                    let &target = labels.get(&label).ok_or_else(unknown)?;
                    if targets.contains_key(&label) {
                        return Err(format!("duplicate function target {label}"));
                    }
                    let f = &bodies[target].mir;
                    let arity = bindings.signature(dispatcher).2.len() - 1;
                    let mismatch = || format!("{kind} signature mismatch for {name}");
                    let count = f.params.len().checked_sub(arity).ok_or_else(mismatch)?;
                    let root = match *binding {
                        Binding::Token(handle) if count == 0 => Root::Token { dispatcher, handle },
                        Binding::Token(_) => return Err(mismatch()),
                        _ => {
                            if !(1..=16).contains(&count) || f.params.len() > 256 {
                                return Err(mismatch());
                            }
                            let fields: Vec<_> = f.params[..count].iter().map(|&v| f.ty(v)).collect();
                            if fields.iter().any(|ty| !matches!(ty, Ty::I64 | Ty::F64 | Ty::Bool)) {
                                return Err("expected scalar capture fields".into());
                            }
                            let id = plan.captures.len();
                            plan.captures.push(Capture { dispatcher, target, fields });
                            Root::Environment(id)
                        }
                    };
                    bindings.check_target(dispatcher, f, count).map_err(|_| mismatch())?;
                    targets.insert(label, (root, arity, false));
                    Ok(())
                };
                if matches!(binding, Binding::Factory) {
                    let unknown = || format!("unknown factory target {name}");
                    let i = names.get(name.as_str()).copied().flatten().ok_or_else(unknown)?;
                    let label = bodies[i].entry.ok_or_else(unknown)?.0;
                    if factory_labels.insert(label, i).is_some() {
                        return Err(format!("duplicate factory {name}"));
                    }
                    let info = super::factory::check(&bodies[i].mir)?;
                    for &target in &info.targets { bind(target)?; }
                    let largest = info.targets.into_iter().filter_map(|label| match targets[&label].0 {
                        Root::Environment(id) => Some(id),
                        _ => None,
                    }).max_by_key(|&id| (plan.captures[id].fields.len(), id));
                    factories.insert(i, Factory {
                        dispatcher, largest, counted: info.counted, calls: info.calls,
                    });
                    if !info.skipped.is_empty() { plan.skipped.insert(i, info.skipped); }
                } else if let Binding::InParent { all } = binding {
                    let i = names.get(name.as_str()).copied().flatten().ok_or_else(unknown)?;
                    let mut seen = HashSet::new();
                    for op in bodies[i].mir.blocks.iter().flat_map(|b| &b.insts) {
                        if let Inst::Alloc { kind: MirAllocKind::Fn { target, .. }, elems, .. } = op
                            && !elems.is_empty() && seen.insert(target.0)
                        {
                            if !all && seen.len() > 1 {
                                return Err(format!("expected one captured target in {name}"));
                            }
                            bind(target.0)?;
                        }
                    }
                    if seen.is_empty() { return Err(format!("no captured targets in {name}")); }
                } else {
                    let label = match name.strip_prefix('@') {
                        Some(key) => names.get(key).copied().flatten().and_then(|i| bodies[i].entry.map(|l| l.0)),
                        None => name.parse().ok(),
                    }.ok_or_else(unknown)?;
                    bind(label)?;
                }
            }
        }
        resolve_factories(&mut factories, &factory_labels, &mut plan)?;
        for (i, body) in bodies.iter().enumerate() {
            let f = &body.mir;
            let forwarding = factories.contains_key(&i);
            let mut rolling = false;
            let mut has_functions = false;
            let mut has_environment = false;
            let mut local = false;
            for block in &f.blocks {
                for op in &block.insts {
                    if let Inst::Call { dest, target, dest_hi, dest_more, args } = op
                        && let Some(&j) = factory_labels.get(&target.0)
                    {
                        let callee = &bodies[j].mir;
                        if !forwarding {
                            if !matches!(f.ret_ty, Some(Ty::I64 | Ty::Bool | Ty::F64))
                                || f.ret_hi_ty.is_some() || !f.ret_more_tys.is_empty()
                            {
                                return Err(format!("expected a scalar factory caller: {}", body.name));
                            }
                            rolling = f.blocks.len() != 1;
                        }
                        if f.ty(*dest) != Ty::HeapRef || dest_hi.is_some() || !dest_more.is_empty()
                            || args.len() != callee.params.len()
                            || args.iter().zip(&callee.params).any(|(&v, &p)| f.ty(v) != callee.ty(p))
                        {
                            return Err(format!("factory call signature mismatch in {}", body.name));
                        }
                        if !forwarding && factories[&j].counted != Some(!f.homes.is_empty() || f.cleanup.is_some()) {
                            return Err("inconsistent factory result cleanup".into());
                        }
                        plan.roots.insert((i, *dest), Root::Environment(plan.factories[&j]));
                        has_functions = true;
                        has_environment = true;
                        continue;
                    }
                    let Inst::Alloc { dest, kind: MirAllocKind::Fn { target, operand, mask }, elems, kinds } = op
                        else { continue };
                    let (root, arity, used) = targets.get_mut(&target.0)
                        .ok_or_else(|| format!("unbound function target {}", target.0))?;
                    let fields = match *root {
                        Root::Token { .. } => &[][..],
                        Root::Environment(id) => {
                            local |= block.id != f.entry;
                            has_environment = true;
                            plan.captures[id].fields.as_slice()
                        }
                    };
                    // Each packed two-bit field must denote a scalar word.
                    let packed = fields.iter().fold(0, |k, _| (k << 2) | 1);
                    if f.ty(*dest) != Ty::HeapRef || *operand as usize != (*arity << 16) | fields.len()
                        || *mask != 0 || elems.len() != fields.len() || *kinds != packed
                        || elems.iter().zip(fields).any(|(&v, &ty)| f.ty(v) != ty)
                    {
                        return Err(if fields.is_empty() {
                            "expected a capture-free function with matching arity"
                        } else { "capture signature mismatch or malformed scalar layout" }.into());
                    }
                    *used = true;
                    plan.roots.insert((i, *dest), *root);
                    has_functions = true;
                }
            }
            if forwarding { continue; }
            if has_environment && f.blocks.iter().filter_map(|b| b.term.as_ref())
                .any(|t| t.successors().any(|dst| dst == f.entry))
            {
                return Err("stack captures require a single entry lifetime".into());
            }
            if rolling {
                let (seed, allocation, chain) = super::carried::factory(f)?;
                let first = plan.capture(i, seed).ok_or("unbound initial factory")?;
                let step = plan.capture(i, allocation).ok_or("unbound loop factory")?;
                if plan.captures[first].dispatcher != plan.captures[step].dispatcher {
                    return Err("loop factories require the same dispatcher".into());
                }
                if !f.homes.is_empty() || f.cleanup.is_some() {
                    let skipped = super::carried_cleanup::factory(f, seed, allocation, &chain)?;
                    plan.skipped.insert(i, skipped);
                }
                // With a single previous value the seed slot becomes free
                // after one iteration. A deeper chain initially aliases the
                // seed, so keep it separate and rotate only new captures.
                let swap = if chain.len() == 1 && !f.blocks[2].insts.iter().any(|op| matches!(op, Inst::Select { .. })) {
                    Some(super::environments::Swap { previous: chain[0], step })
                } else { None };
                plan.rings.insert(i, super::environments::Ring { allocation, depth: chain.len() as i64, swap });
                continue;
            }
            if local && super::local_capture::check(f).is_err() {
                let (allocation, header, chain) = super::carried::plan(f)?;
                if !f.homes.is_empty() || f.cleanup.is_some() {
                    plan.skipped.insert(i, super::carried_cleanup::check(f, allocation, header, &chain)?);
                }
                plan.rings.insert(i, super::environments::Ring { allocation, depth: chain.len() as i64, swap: None });
                continue;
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

struct Factory {
    dispatcher: usize,
    largest: Option<usize>,
    counted: Option<bool>,
    calls: Vec<u32>,
}

// Propagate the buffer requirement and transfer convention from leaves
// to callers. A worklist avoids recursion and repeated scans of wrappers.
fn resolve_factories(
    factories: &mut HashMap<usize, Factory>, labels: &HashMap<u32, usize>, plan: &mut Plan,
) -> Result<(), String> {
    let mut callers: HashMap<usize, Vec<usize>> = HashMap::new();
    let mut ready = Vec::new();
    for (&i, factory) in factories.iter() {
        if factory.calls.is_empty() { ready.push(i); }
        for label in &factory.calls {
            let &callee = labels.get(label).ok_or("unbound forwarded factory")?;
            if factories[&callee].dispatcher != factory.dispatcher {
                return Err("forwarded factories require the same dispatcher".into());
            }
            callers.entry(callee).or_default().push(i);
        }
    }
    while let Some(i) = ready.pop() {
        let largest = factories[&i].largest.ok_or("factory without a capture")?;
        let counted = factories[&i].counted.ok_or("factory without a transfer convention")?;
        plan.factories.insert(i, largest);
        for &parent in callers.get(&i).into_iter().flatten() {
            let node = factories.get_mut(&parent).unwrap();
            if node.counted.replace(counted).is_some_and(|old| old != counted) {
                return Err("inconsistent factory result cleanup".into());
            }
            let rank = |id: usize| (plan.captures[id].fields.len(), id);
            if node.largest.is_none_or(|old| rank(old) < rank(largest)) {
                node.largest = Some(largest);
            }
            // Only the outstanding edge count matters after building callers.
            node.calls.pop();
            if node.calls.is_empty() { ready.push(parent); }
        }
    }
    if plan.factories.len() != factories.len() { return Err("recursive factory forwarding".into()); }
    Ok(())
}

// Recognize the complete same-block lifetime of each counted function
// root, including the exception pad. No saved bits or unit tokens may
// flow into executable code. Every remaining use is checked by callbacks.
fn cleanup(f: &MirFunc) -> Result<HashSet<ValueId>, String> {
    let bad = "unsupported function root cleanup";
    let mut homes = HashSet::new();
    let mut skipped = HashSet::new();
    let mut live = HashMap::new();
    let mut factory_results = HashSet::new();
    let mut released = HashSet::new();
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
                // A counted factory transfers an already retained owner.
                [Inst::Call { dest, .. },
                 Inst::Cast { dest: bits, kind: Cast::Word, src, to: Ty::I64 },
                 Inst::HomeStore { home, value, .. }, tail @ ..] if f.ty(*dest) == Ty::HeapRef => {
                    if src != dest || bits != value || !homes.insert(*home) {
                        return Err(bad.into());
                    }
                    live.insert(*home, *dest);
                    factory_results.insert(*dest);
                    skipped.extend(ops[1..3].iter().map(Inst::dest));
                    ops = tail;
                }
                [Inst::Call { dest, .. }, ..] if f.ty(*dest) == Ty::HeapRef => return Err(bad.into()),
                [Inst::Const { dest, c: MirConst::I64(0) },
                 Inst::HomeStore { home, value, .. },
                 Inst::RcDec { src, guard: None, .. }, tail @ ..] => {
                    if dest != value || live.remove(home) != Some(*src) { return Err(bad.into()); }
                    if factory_results.contains(src) { released.insert(*src); }
                    skipped.extend(ops[..3].iter().map(Inst::dest));
                    ops = tail;
                }
                [Inst::Alloc { kind: MirAllocKind::Fn { .. }, .. } | Inst::HomeLoad { .. }
                 | Inst::HomeStore { .. } | Inst::RcInc { .. } | Inst::RcDec { .. }, ..] => {
                    return Err(bad.into());
                }
                [op, ..] if !released.is_empty()
                    && op.operands().iter().any(|v| released.contains(v)) => return Err(bad.into()),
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

    #[test]
    fn forwarding_uses_the_largest_reachable_capture_and_rejects_cycles() {
        let labels = HashMap::from([(10, 0), (11, 1), (12, 2)]);
        let graph = || HashMap::from([
            (0, Factory { dispatcher: 0, largest: Some(0), counted: Some(true), calls: vec![] }),
            (1, Factory { dispatcher: 0, largest: Some(1), counted: Some(true), calls: vec![] }),
            (2, Factory { dispatcher: 0, largest: None, counted: None, calls: vec![10, 11] }),
            (3, Factory { dispatcher: 0, largest: Some(0), counted: Some(true), calls: vec![12] }),
        ]);
        let run = |mut nodes| {
            let mut plan = Plan::default();
            for n in [1, 3] {
                plan.captures.push(Capture { dispatcher: 0, target: n, fields: vec![Ty::I64; n] });
            }
            resolve_factories(&mut nodes, &labels, &mut plan)?;
            Ok::<_, String>(plan.factories)
        };
        let sizes = run(graph()).unwrap();
        assert_eq!(sizes, HashMap::from([(0, 0), (1, 1), (2, 1), (3, 1)]));
        let mut nodes = graph();
        nodes.get_mut(&0).unwrap().calls.push(12);
        assert_eq!(run(nodes).unwrap_err(), "recursive factory forwarding");
        let mut nodes = graph();
        nodes.get_mut(&1).unwrap().dispatcher = 1;
        assert!(run(nodes).unwrap_err().contains("same dispatcher"));
        let mut nodes = graph();
        nodes.get_mut(&1).unwrap().counted = Some(false);
        assert!(run(nodes).unwrap_err().contains("cleanup"));
        let mut nodes = graph();
        nodes.get_mut(&2).unwrap().calls.push(99);
        assert_eq!(run(nodes).unwrap_err(), "unbound forwarded factory");
    }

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

    fn captured(count: u32) -> [NativeBody; 2] {
        let mut target = MirFunc::new("lambda");
        target.ret_ty = Some(Ty::I64);
        target.params = (0..count).map(ValueId).collect();
        target.types = vec![Ty::I64; count as usize];
        target.blocks[0].term = Some(Terminator::Return {
            lo: Some(ValueId(0)), hi: None, more: vec![],
        });
        let mut parent = MirFunc::new("outer");
        parent.ret_ty = Some(Ty::I64);
        parent.params = vec![ValueId(0)];
        parent.types = vec![Ty::I64, Ty::HeapRef, Ty::I64];
        parent.blocks[0].insts = vec![
            Inst::Alloc {
                dest: ValueId(1), kind: MirAllocKind::Fn { target: Label(42), operand: count, mask: 0 },
                elems: vec![ValueId(0); count as usize],
                kinds: (0..count).fold(0, |k, _| (k << 2) | 1),
            },
            Inst::CallIndirect { dest: ValueId(2), callee: ValueId(1), args: vec![], pair: None, dicts: 0 },
        ];
        parent.blocks[0].term = Some(Terminator::Return {
            lo: Some(ValueId(2)), hi: None, more: vec![],
        });
        [
            NativeBody { name: "lambda".into(), entry: Some(Label(42)), mir: target },
            NativeBody { name: "outer".into(), entry: Some(Label(43)), mir: parent },
        ]
    }

    #[test]
    fn captured_roots_require_scalar_layout_and_a_single_entry_lifetime() {
        use super::super::BlockId;
        let mut bindings = callbacks::Bindings::default();
        let symbol = bindings.dispatcher("invoke", "i64,i64").unwrap();
        let mut names = Functions::default();
        names.add_capture("@lambda", false, symbol).unwrap();
        for n in [0, 17] { assert!(names.plan(&captured(n), &bindings).is_err()); }
        for n in [1, 16] {
            let plan = names.plan(&captured(n), &bindings).unwrap();
            assert_eq!(plan.handle(1, ValueId(1)), None);
            assert_eq!(plan.capture(1, ValueId(1)), Some(0));
            assert_eq!(plan.captures[0].fields, vec![Ty::I64; n as usize]);
            assert_eq!(plan.captures[0].target, 0);
        }
        let mut bodies = captured(1);
        for ty in [Ty::HeapRef, Ty::F64, Ty::Bool] {
            bodies[0].mir.types[0] = ty;
            assert!(names.plan(&bodies, &bindings).is_err());
        }
        bodies[0].mir.types[0] = Ty::I64;
        for (operand, mask, kinds) in [(0, 0, 1), (65537, 0, 1), (1, 1, 1), (1, 0, 2), (1, 0, 0)] {
            bodies[1].mir.blocks[0].insts[0] = Inst::Alloc {
                dest: ValueId(1), kind: MirAllocKind::Fn { target: Label(42), operand, mask },
                elems: vec![ValueId(0)], kinds,
            };
            assert!(names.plan(&bodies, &bindings).is_err());
        }
        let mut bodies = captured(1);
        bodies[1].mir.blocks[0].term = Some(Terminator::Jump { dest: BlockId(0) });
        assert!(names.plan(&bodies, &bindings).is_err());
        let mut bodies = captured(1);
        let mut later = bodies[1].mir.blocks[0].clone();
        later.id = BlockId(1);
        bodies[1].mir.blocks[0].insts.clear();
        bodies[1].mir.blocks[0].term = Some(Terminator::Jump { dest: later.id });
        bodies[1].mir.blocks.push(later);
        assert!(names.plan(&bodies, &bindings).is_ok());
    }

    #[test]
    fn captured_bindings_keep_declaration_order_and_disallow_token_aliases() {
        let mut bindings = callbacks::Bindings::default();
        let symbol = bindings.dispatcher("invoke", "i64,i64").unwrap();
        let mut bodies = Vec::from(captured(1));
        let [mut other, _] = captured(1);
        other.name = "second".into();
        other.entry = Some(Label(12));
        bodies.push(other);
        let f = &mut bodies[1].mir;
        f.types.extend([Ty::HeapRef, Ty::HeapRef]);
        for (v, label) in [(3, 42), (4, 12)] {
            f.blocks[0].insts.push(Inst::Alloc {
                dest: ValueId(v), kind: MirAllocKind::Fn { target: Label(label), operand: 1, mask: 0 },
                elems: vec![ValueId(0)], kinds: 1,
            });
        }
        let mut single = Functions::default();
        single.add_capture("outer", true, symbol).unwrap();
        assert!(single.plan(&bodies, &bindings).is_err());
        let mut all = Functions::default();
        all.add_all("outer", symbol).unwrap();
        let plan = all.plan(&bodies, &bindings).unwrap();
        assert_eq!(plan.captures.len(), 2);
        assert_eq!(plan.capture(1, ValueId(1)), Some(0));
        assert_eq!(plan.capture(1, ValueId(3)), Some(0));
        assert_eq!(plan.capture(1, ValueId(4)), Some(1));
        all.add_capture("@second", false, symbol).unwrap();
        assert!(all.plan(&bodies, &bindings).is_err());
        let mut reverse = Functions::default();
        assert!(reverse.add_capture("12,,42", false, symbol).is_err());
        reverse.add_capture("12,42", false, symbol).unwrap();
        assert_eq!(reverse.plan(&bodies, &bindings).unwrap().capture(1, ValueId(4)), Some(0));
        reverse.add("@outer", "1", symbol).unwrap();
        assert!(reverse.plan(&bodies, &bindings).err().unwrap().contains("cannot mix"));
    }

    #[test]
    fn stack_environments_reach_a_dispatch_site_but_never_escape() {
        let mut bindings = callbacks::Bindings::default();
        let symbol = bindings.dispatcher("invoke", "i64,i64").unwrap();
        let mut names = Functions::default();
        names.add_capture("outer", true, symbol).unwrap();
        let mut bodies = captured(1);
        let named = names.plan(&bodies, &bindings).unwrap();
        let plan = bindings.plan(&bodies, &HashMap::new(), &named).unwrap();
        assert_eq!(plan[&(1, ValueId(1))], symbol);
        bodies[1].mir.blocks[0].term = Some(Terminator::Return {
            lo: Some(ValueId(1)), hi: None, more: vec![],
        });
        assert!(bindings.plan(&bodies, &HashMap::new(), &named).unwrap_err().contains("escaped"));
    }

    #[test]
    fn counted_factory_transfers_one_owner_to_a_fresh_caller_slot() {
        let [target, mut producer] = captured(1);
        let f = &mut producer.mir;
        f.ret_ty = Some(Ty::HeapRef);
        f.types[2] = Ty::Bool;
        f.blocks[0].insts[1] = Inst::RcInc { dest: ValueId(2), src: ValueId(1), guard: None };
        f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(1)), hi: None, more: vec![] });
        let mut caller = counted();
        caller.types.push(Ty::I64);
        caller.params.push(ValueId(8));
        caller.blocks[0].insts[0] = Inst::Call {
            dest: ValueId(0), target: Label(43), args: vec![ValueId(8)],
            dest_hi: None, dest_more: vec![],
        };
        caller.blocks[0].insts.remove(1);
        let mut bodies = [NativeBody { name: "caller".into(), entry: None, mir: caller }, producer, target];
        let mut bindings = callbacks::Bindings::default();
        let symbol = bindings.dispatcher("invoke", "i64,i64").unwrap();
        let mut names = Functions::default();
        names.add_factory("outer", symbol).unwrap();
        let plan = names.plan(&bodies, &bindings).unwrap();
        assert_eq!(plan.factories[&1], 0);
        assert_eq!(plan.capture(0, ValueId(0)), Some(0));
        assert_eq!(plan.capture(1, ValueId(1)), Some(0));
        assert!(plan.skip(1, ValueId(2)));
        for v in [2, 3, 5, 6, 7] { assert!(plan.skip(0, ValueId(v))); }
        assert!(!plan.skip(0, ValueId(4)));
        let invalid = |bodies: &[NativeBody]| assert!(names.plan(bodies, &bindings).is_err());
        bodies[0].mir.types[8] = Ty::Bool;
        invalid(&bodies);
        bodies[0].mir.types[8] = Ty::I64;
        let ops = &mut bodies[0].mir.blocks[0].insts;
        let invoke = ops.remove(3);
        ops.push(invoke);
        invalid(&bodies);
        let ops = &mut bodies[0].mir.blocks[0].insts;
        let invoke = ops.pop().unwrap();
        ops.insert(3, invoke);
        let retain = bodies[1].mir.blocks[0].insts.pop().unwrap();
        invalid(&bodies);
        bodies[1].mir.blocks[0].insts.extend([retain.clone(), retain]);
        invalid(&bodies);
        bodies[1].mir.blocks[0].insts.pop();
        bodies[1].mir.blocks[0].term = Some(Terminator::Return {
            lo: Some(ValueId(0)), hi: None, more: vec![],
        });
        invalid(&bodies);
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
