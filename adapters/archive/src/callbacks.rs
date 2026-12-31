//! Scalar callbacks borrow opaque handles. Prove each handle's role on
//! the original MIR before encoding any of them as ordinary I64 values.
use super::{Callee, Inst, MirFunc, NativeBody, Terminator, Ty, ValueId, owning};
use std::collections::{HashMap, HashSet};

struct Dispatcher {
    name: String,
    result: Ty,
    params: Vec<Ty>, // includes the initial I64 token
}

#[derive(Default)]
pub struct Bindings {
    functions: HashMap<String, HashMap<usize, usize>>,
    dispatchers: Vec<Dispatcher>,
}

struct Slot {
    binding: Option<usize>,
    resolved: Option<usize>,
    sources: Vec<usize>,
}

// Maps a selected body and original handle value to its typed import.
pub(super) type Plan = HashMap<(usize, ValueId), usize>;

fn resolve(slots: &mut [Slot], pending: &mut Vec<usize>, slot: usize, dispatcher: usize)
    -> Result<(), String>
{
    let param = &mut slots[slot];
    if param.binding.is_some_and(|id| id != dispatcher)
        || param.resolved.is_some_and(|id| id != dispatcher)
    {
        return Err("conflicting callback dispatchers for one handle".into());
    }
    if param.resolved.is_none() {
        param.resolved = Some(dispatcher);
        pending.push(slot);
    }
    Ok(())
}

// Connect local choices before adding direct-call forwarding edges.
// Visit unbound origins first. A merge reachable from even one unbound
// entry can only be forwarded, never invoked locally. A bound merge gets
// a representative contract. The reverse dispatch walk below checks it
// against *all* origins, including backedges and forwarding wrappers.
fn connect_choices(
    handles: &Plan, slots: &mut [Slot], links: Vec<((usize, ValueId), usize)>,
) -> Result<(), String> {
    if links.is_empty() { return Ok(()); }
    let mut outgoing = vec![Vec::new(); slots.len()];
    for (input, dst) in links {
        let &src = handles.get(&input).ok_or("callback choice requires handle inputs")?;
        outgoing[src].push(dst);
        slots[dst].sources.push(src);
    }
    let mut reached = vec![false; slots.len()];
    let mut pending = Vec::new();
    for bound in [false, true] {
        for (i, slot) in slots.iter().enumerate() {
            if slot.sources.is_empty() && slot.binding.is_some() == bound && !outgoing[i].is_empty() {
                pending.push(i);
            }
        }
        while let Some(src) = pending.pop() {
            for &dst in &outgoing[src] {
                if !reached[dst] {
                    reached[dst] = true;
                    slots[dst].binding = slots[src].binding;
                    pending.push(dst);
                }
            }
        }
    }
    if slots.iter().enumerate().any(|(i, slot)| !slot.sources.is_empty() && !reached[i]) {
        return Err("callback choice has no local origin".into());
    }
    Ok(())
}

impl Bindings {
    pub fn is_empty(&self) -> bool { self.dispatchers.is_empty() }

    pub fn add(&mut self, function: &str, position: &str, symbol: &str, signature: &str)
        -> Result<(), String>
    {
        if function.is_empty() || function.starts_with("--") || function.contains([',', '\0', '\n', '\r']) {
            return Err("invalid callback function".into());
        }
        let index = position.parse::<usize>().map_err(|_| "invalid callback index")?;
        if self.functions.get(function).is_some_and(|map| map.contains_key(&index)) {
            return Err(format!("duplicate callback binding for {function} {index}"));
        }
        let id = self.dispatcher(symbol, signature)?;
        self.functions.entry(function.into()).or_default().insert(index, id);
        Ok(())
    }

    pub(super) fn dispatcher(&mut self, symbol: &str, signature: &str) -> Result<usize, String> {
        if symbol.is_empty() || symbol.starts_with("--") || symbol.contains([',', '\0', '\n', '\r']) {
            return Err("invalid callback symbol".into());
        }
        let mut types = signature.split(',').map(|tag| match tag {
            "i64" => Ok(Ty::I64),
            "f64" => Ok(Ty::F64),
            "bool" => Ok(Ty::Bool),
            _ => Err(format!("invalid callback signature type {tag:?}")),
        });
        let result = types.next().ok_or("missing callback signature")??;
        let params = types.collect::<Result<Vec<_>, _>>()?;
        if params.first() != Some(&Ty::I64) || params.len() > 256 {
            return Err("callback signature requires a leading i64 handle and at most 256 parameters".into());
        }
        let id = if let Some(id) = self.dispatchers.iter().position(|d| d.name == symbol) {
            let prev = &self.dispatchers[id];
            if prev.result != result || prev.params != params {
                return Err(format!("conflicting callback signatures for {symbol}"));
            }
            id
        } else {
            self.dispatchers.push(Dispatcher { name: symbol.into(), result, params });
            self.dispatchers.len() - 1
        };
        Ok(id)
    }

    pub(super) fn len(&self) -> usize { self.dispatchers.len() }

    pub(super) fn signature(&self, id: usize) -> (&str, Ty, &[Ty]) {
        let sig = &self.dispatchers[id];
        (&sig.name, sig.result, &sig.params)
    }

    // A closure target takes its captures as leading arguments, then the
    // arguments of the dispatcher after the environment pointer.
    pub(super) fn check_target(&self, id: usize, f: &MirFunc, fields: usize) -> Result<(), String> {
        let sig = self.dispatchers.get(id).ok_or("unknown callback dispatcher")?;
        if f.ret_ty != Some(sig.result) || f.ret_hi_ty.is_some() || !f.ret_more_tys.is_empty()
            || f.params.len() != fields + sig.params.len() - 1
            || f.params[fields..].iter().zip(&sig.params[1..]).any(|(&v, &ty)| f.ty(v) != ty)
        {
            return Err(format!("{}: callback signature mismatch for {}", f.name, sig.name));
        }
        Ok(())
    }

    pub(super) fn plan(
        &self, bodies: &[NativeBody], labels: &HashMap<u32, Callee>,
        named: &super::named::Plan,
    ) -> Result<Plan, String> {
        let mut params = HashMap::new();
        let mut slots = Vec::new();
        let mut seen = HashSet::new();
        let mut links = Vec::new();
        for (i, body) in bodies.iter().enumerate() {
            let bindings = self.functions.get(&body.name);
            if let Some(declared) = bindings {
                if !seen.insert(&body.name) {
                    return Err(format!("ambiguous callback function {}", body.name));
                }
                for &position in declared.keys() {
                    if !body.mir.params.get(position).is_some_and(|&v| body.mir.ty(v) == Ty::HeapRef) {
                        return Err(format!("unused callback binding for {} {position}", body.name));
                    }
                }
            }
            for (position, &v) in body.mir.params.iter().enumerate() {
                if body.mir.ty(v) != Ty::HeapRef { continue; }
                if body.mir.ret_hi_ty.is_some() {
                    return Err(format!("{}: callback functions require a scalar result", body.name));
                }
                if owning(&body.name) || params.insert((i, v), slots.len()).is_some() {
                    return Err(format!("{}: expected distinct borrowed callback parameters", body.name));
                }
                let binding = bindings.and_then(|m| m.get(&position)).copied();
                slots.push(Slot { binding, resolved: None, sources: Vec::new() });
            }
            // Declare every handle before resolving phi sources. Loop
            // backedges can refer to values in later blocks.
            let f = &body.mir;
            for inst in f.blocks.iter().flat_map(|b| &b.insts) {
                if !inst.dests().any(|v| f.ty(v) == Ty::HeapRef) { continue; }
                let dest = inst.dest();
                let slot = slots.len();
                let binding = match inst {
                    Inst::Phi { ty: Ty::HeapRef, args, .. } if !args.is_empty() => {
                        links.extend(args.iter().map(|&(_, v)| ((i, v), slot)));
                        None
                    }
                    Inst::Select { ty: Ty::HeapRef, cond, then, els, .. } if f.ty(*cond) == Ty::Bool => {
                        links.extend([((i, *then), slot), ((i, *els), slot)]);
                        None
                    }
                    Inst::Alloc { .. } => Some(named.dispatcher(i, dest)
                        .ok_or("callback allocation requires a validated named function")?),
                    Inst::Call { dest_hi: None, dest_more, .. } if dest_more.is_empty() => {
                        Some(named.dispatcher(i, dest)
                            .ok_or("callback result requires a validated factory")?)
                    }
                    _ => return Err(format!("{}: unsupported callback handle definition", body.name)),
                };
                if f.ty(dest) != Ty::HeapRef || params.insert((i, dest), slot).is_some() {
                    return Err("invalid callback handle definition".into());
                }
                slots.push(Slot { binding, resolved: None, sources: Vec::new() });
            }
        }
        if seen.len() != self.functions.len() {
            return Err("unused callback binding (expected a selected HeapRef parameter)".into());
        }

        connect_choices(&params, &mut slots, links)?;
        // One synthetic result per factory keeps the number of links linear
        // in call sites plus returns. The representative specifies the
        // dispatcher, while each actual allocation retains its own layout.
        let mut results = HashMap::with_capacity(named.factories.len());
        for (&i, &capture) in &named.factories {
            let dispatcher = named.captures[capture].dispatcher;
            results.insert(i, slots.len());
            slots.push(Slot { binding: Some(dispatcher), resolved: None, sources: Vec::new() });
        }
        let mut pending = Vec::new();
        for (i, body) in bodies.iter().enumerate() {
            let f = &body.mir;
            let handle = |v| f.ty(v) == Ty::HeapRef;
            for block in &f.blocks {
                for inst in &block.insts {
                    if named.has_cleanup(i) && named.skip(i, inst.dest()) { continue; }
                    match inst {
                        Inst::Phi { .. } | Inst::Select { .. } | Inst::Alloc { .. }
                            if params.contains_key(&(i, inst.dest())) => {}
                        Inst::ClearWord { dest, value }
                            if f.ty(*dest) == Ty::Bool && params.contains_key(&(i, *value)) => {}

                        Inst::CallIndirect { callee, args, dest, pair, dicts } => {
                            let slot = *params.get(&(i, *callee)).ok_or("unbound callback parameter")?;
                            let id = slots[slot].binding.ok_or_else(|| {
                                format!("{}: unbound callback parameter {callee}", body.name)
                            })?;
                            let sig = &self.dispatchers[id];
                            if pair.is_some() || *dicts != 0 || f.ty(*dest) != sig.result
                                || args.len() + 1 != sig.params.len()
                                || args.iter().zip(&sig.params[1..]).any(|(&v, &ty)| f.ty(v) != ty)
                            {
                                return Err(format!("{}: callback signature mismatch for {}", body.name, sig.name));
                            }
                            resolve(&mut slots, &mut pending, slot, id)?;
                        }
                        Inst::Call { target, args, dest, .. } => {
                            let j = labels.get(&target.0).ok_or("missing call target")?.index as usize;
                            let callee = &bodies[j].mir;
                            if let Some(&capture) = named.factories.get(&j) {
                                if named.capture(i, *dest) != Some(capture) || !handle(*dest) {
                                    return Err("callback result does not match the called factory".into());
                                }
                                let dst = params[&(i, *dest)];
                                slots[dst].sources.push(results[&j]);
                            } else if handle(*dest) {
                                return Err("callback result requires a validated factory".into());
                            }
                            if callee.params.len() != args.len() {
                                return Err("callback forwarding arity mismatch".into());
                            }
                            for (&arg, &param) in args.iter().zip(&callee.params) {
                                match (params.get(&(i, arg)), params.get(&(j, param))) {
                                    (Some(&src), Some(&dst)) => slots[dst].sources.push(src),
                                    (None, None) if !handle(arg) => {}
                                    _ => return Err("callback forwarding requires matching handle slots".into()),
                                }
                            }
                        }
                        _ if inst.operands().into_iter().any(handle) => {
                            return Err(format!("{}: unsupported callback handle use", body.name));
                        }
                        _ => {}
                    }
                }
                // The factory validator proves that each return originates
                // in this factory's allocation or a forwarded factory call.
                if let Some(&result) = results.get(&i)
                    && let Some(Terminator::Return { lo: Some(v), hi: None, more }) = &block.term
                    && more.is_empty()
                {
                    let &src = params.get(&(i, *v)).ok_or("expected a factory return handle")?;
                    slots[result].sources.push(src);
                    continue;
                }
                if block.term.as_ref().is_some_and(|term| term.uses().any(handle)) {
                    return Err(format!("{}: callback handle escaped", body.name));
                }
            }
        }
        // Only a bound call proves a dispatcher. Propagate its identity
        // backwards through wrappers and cycles, once per parameter.
        while let Some(dst) = pending.pop() {
            let id = slots[dst].resolved.unwrap();
            for src in std::mem::take(&mut slots[dst].sources) {
                resolve(&mut slots, &mut pending, src, id)?;
            }
        }
        for &result in results.values() {
            if slots[result].resolved.is_none() {
                return Err("unbound factory result without a dispatch site".into());
            }
        }
        // A dispatcher can be a generated definition or an external
        // import. The encoder assigns its final call index after validation.
        for slot in params.values_mut() {
            *slot = slots[*slot].resolved
                .ok_or("unbound callback parameter without a dispatch site")?;
        }
        Ok(params)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use super::super::{CALL, Group, Imports};
    use compiler::native_mir::Label;

    fn body(name: &str, label: u32, targets: &[u32], invoke: bool) -> NativeBody {
        let mut f = MirFunc::new(name);
        f.params = vec![ValueId(0), ValueId(1)];
        f.types = vec![Ty::HeapRef, Ty::I64];
        f.ret_ty = Some(Ty::I64);
        let mut result = ValueId(1);
        for &target in targets {
            let dest = ValueId(f.types.len() as u32);
            f.types.push(Ty::I64);
            f.blocks[0].insts.push(Inst::Call {
                dest, target: Label(target), dest_hi: None, dest_more: vec![], args: vec![ValueId(0), result],
            });
            result = dest;
        }
        if invoke {
            let dest = ValueId(f.types.len() as u32);
            f.types.push(Ty::I64);
            f.blocks[0].insts.push(Inst::CallIndirect {
                dest, callee: ValueId(0), args: vec![result], dicts: 0, pair: None,
            });
            result = dest;
        }
        f.blocks[0].term = Some(Terminator::Return { lo: Some(result), hi: None, more: vec![] });
        NativeBody { name: name.into(), entry: Some(Label(label)), mir: f }
    }

    fn encode(bodies: &[NativeBody], bindings: &[(&str, &str)]) -> Result<Group, String> {
        let mut opts = Imports::default();
        for &(name, symbol) in bindings {
            opts.callbacks.add(name, "0", symbol, "i64,i64,i64")?;
        }
        Group::encode(bodies, true, true, &opts, "x86_64", true)
    }

    #[test]
    fn forwarding_cycles_require_a_bound_invocation() {
        let relay = body("relay", 1, &[2], false);
        let mut group = [relay, body("use_it", 2, &[1], false)];
        let bound = [("use_it", "dispatch")];
        assert!(encode(&group, &bound).err().unwrap().contains("without a dispatch site"));
        group[1] = body("use_it", 2, &[1], true);
        let code = encode(&group, &bound).unwrap();
        assert_eq!(code.imports, ["dispatch"]);
        let site = code.sites[&(1, ValueId(3))] as usize;
        // Two selected definitions and a trap reporter precede the dispatcher.
        assert_eq!(&code.words[site..site + 5], &[CALL, 3, 2, 0, 2]);
        assert_eq!(encode(&group, &[("relay", "dispatch"), bound[0]]).unwrap().words, code.words);
        assert!(encode(&group, &[("relay", "dispatch")]).is_err());
    }

    #[test]
    fn forwarded_handle_requires_consistent_dispatchers_and_positions() {
        let mut bodies = [
            body("relay", 1, &[2, 3], false),
            body("first", 2, &[], true),
            body("second", 3, &[], true),
        ];
        let agree = [("first", "apply"), ("second", "apply")];
        assert_eq!(encode(&bodies, &agree).unwrap().imports, ["apply"]);
        assert!(encode(&bodies, &[agree[0], ("second", "other")]).is_err());
        if let Inst::Call { args, .. } = &mut bodies[0].mir.blocks[0].insts[0] {
            args[0] = ValueId(1); // ordinary I64 cannot stand in for a handle
        }
        assert!(encode(&bodies, &agree).err().unwrap().contains("matching handle slots"));
        if let Inst::Call { args, .. } = &mut bodies[0].mir.blocks[0].insts[0] {
            args[0] = ValueId(0);
            args[1] = ValueId(0); // nor may a handle alias an ordinary argument
        }
        assert!(encode(&bodies, &agree).err().unwrap().contains("matching handle slots"));
    }

    #[test]
    fn rejects_callback_aliases_nonparameter_handles_and_unsupported_invocations() {
        let bindings = [("invoke", "apply")];
        let invoke = || body("invoke", 1, &[], true);
        let mut alias = invoke();
        alias.mir.params.push(ValueId(0));
        assert!(encode(&[alias], &bindings).is_err());
        let mut local = invoke();
        local.mir.types.push(Ty::HeapRef);
        local.mir.blocks[0].insts.insert(0, Inst::HomeLoad { dest: ValueId(3), home: 0 });
        local.mir.homes.push(Ty::HeapRef);
        assert!(encode(&[local], &bindings).is_err());
        let mut dictionary = invoke();
        if let Inst::CallIndirect { dicts, .. } = &mut dictionary.mir.blocks[0].insts[0] {
            *dicts = 1;
        }
        assert!(encode(&[dictionary], &bindings).is_err());
        let mut pair = invoke();
        pair.mir.types.push(Ty::I64);
        if let Inst::CallIndirect { pair, .. } = &mut pair.mir.blocks[0].insts[0] {
            *pair = Some((ValueId(3), Label(2)));
        }
        assert!(encode(&[pair], &bindings).is_err());
    }
    fn choose(forward: bool) -> NativeBody {
        use super::super::BlockId;
        let mut f = MirFunc::new("choose");
        f.ret_ty = Some(Ty::I64);
        f.params = (0..4).map(ValueId).collect();
        f.types = vec![Ty::Bool, Ty::HeapRef, Ty::HeapRef, Ty::I64, Ty::HeapRef, Ty::I64, Ty::Bool];
        for i in 1..=3 {
            let mut block = f.blocks[0].clone();
            block.id = BlockId(i);
            block.term = Some(Terminator::Jump { dest: BlockId(3) });
            f.blocks.push(block);
        }
        f.blocks[0].term = Some(Terminator::Br {
            cond: ValueId(0), taken: BlockId(1), not_taken: BlockId(2),
        });
        let join = &mut f.blocks[3];
        join.insts.push(Inst::Phi {
            dest: ValueId(4), ty: Ty::HeapRef,
            args: vec![(BlockId(1), ValueId(1)), (BlockId(2), ValueId(2))],
        });
        join.insts.push(if forward {
            Inst::Call {
                dest: ValueId(5), target: Label(2), dest_hi: None, dest_more: vec![],
                args: vec![ValueId(4), ValueId(3)],
            }
        } else {
            Inst::CallIndirect {
                dest: ValueId(5), callee: ValueId(4), dicts: 0, pair: None, args: vec![ValueId(3)],
            }
        });
        join.insts.push(Inst::ClearWord { dest: ValueId(6), value: ValueId(4) });
        join.term = Some(Terminator::Return { lo: Some(ValueId(5)), hi: None, more: vec![] });
        NativeBody { name: "choose".into(), entry: Some(Label(1)), mir: f }
    }

    #[test]
    fn invoked_choice_requires_agreeing_bindings_on_every_input() {
        let mut opts = Imports::default();
        opts.callbacks.add("choose", "1", "apply", "i64,i64,i64").unwrap();
        let encode = |opts: &Imports| Group::encode(&[choose(false)], true, false, opts, "x86_64", false);
        assert!(encode(&opts).err().unwrap().contains("unbound callback"));
        opts.callbacks.add("choose", "2", "apply", "i64,i64,i64").unwrap();
        let group = encode(&opts).unwrap();
        assert_eq!(group.imports, ["apply"]);
        let site = group.sites[&(0, ValueId(5))] as usize;
        assert_eq!(&group.words[site..site + 8], &[CALL, 1, 2, 0, 1, super::super::CONST, 1, 0]);
        let mut bad = Imports::default();
        bad.callbacks.add("choose", "1", "apply", "i64,i64,i64").unwrap();
        bad.callbacks.add("choose", "2", "other", "i64,i64,i64").unwrap();
        assert!(encode(&bad).err().unwrap().contains("conflicting callback"));
    }

    #[test]
    fn forwarded_choice_inherits_the_receiving_contract() {
        let bodies = [choose(true), body("receiver", 2, &[], true)];
        let group = encode(&bodies, &[("receiver", "apply")]).unwrap();
        assert_eq!(group.imports, ["apply"]);
        let mut bad = Imports::default();
        bad.callbacks.add("receiver", "0", "apply", "i64,i64,i64").unwrap();
        bad.callbacks.add("choose", "2", "other", "i64,i64,i64").unwrap();
        assert!(Group::encode(&bodies, false, false, &bad, "aarch64", true)
            .err().unwrap().contains("conflicting callback"));
    }

    #[test]
    fn choice_cycles_need_a_real_origin_and_propagate_unbound_sources() {
        let handles = (0..4).map(|i| ((0, ValueId(i)), i as usize)).collect();
        let slot = |binding| Slot { binding, resolved: None, sources: Vec::new() };
        let mut slots = [slot(Some(0)), slot(None), slot(None), slot(None)];
        let cycle = vec![((0, ValueId(3)), 2), ((0, ValueId(2)), 3)];
        assert!(connect_choices(&handles, &mut slots, cycle.clone()).is_err());
        let mut slots = [slot(Some(0)), slot(None), slot(None), slot(None)];
        let mut links = cycle;
        links.extend([((0, ValueId(0)), 2), ((0, ValueId(1)), 3)]);
        connect_choices(&handles, &mut slots, links).unwrap();
        assert_eq!(slots[2].binding, None);
        assert_eq!(slots[3].binding, None);
    }

    #[test]
    fn select_planner_checks_both_handles_and_rejects_an_integer_alias() {
        // This compiler revision only emits phis for HeapRef choices.
        // Test the planner directly, keeping the outer MIR verifier intact.
        let mut body = choose(false);
        let mut ops = std::mem::take(&mut body.mir.blocks[3].insts);
        ops[0] = Inst::Select {
            dest: ValueId(4), ty: Ty::HeapRef, cond: ValueId(0), then: ValueId(1), els: ValueId(2),
        };
        let term = body.mir.blocks[3].term.take();
        body.mir.blocks.truncate(1);
        body.mir.blocks[0].insts = ops;
        body.mir.blocks[0].term = term;
        let mut bindings = Bindings::default();
        bindings.add("choose", "1", "apply", "i64,i64,i64").unwrap();
        bindings.add("choose", "2", "apply", "i64,i64,i64").unwrap();
        let plan = |body: &NativeBody| {
            bindings.plan(std::slice::from_ref(body), &HashMap::new(), &Default::default())
        };
        assert_eq!(plan(&body).unwrap()[&(0, ValueId(4))], 0);
        if let Inst::Select { els, .. } = &mut body.mir.blocks[0].insts[0] {
            *els = ValueId(3);
        }
        assert!(plan(&body).is_err());
    }

    fn factory_bodies() -> Vec<NativeBody> {
        use compiler::native_mir::MirAllocKind;
        let mut caller = MirFunc::new("caller");
        caller.params = vec![ValueId(0)];
        caller.types = vec![Ty::I64, Ty::HeapRef, Ty::I64];
        caller.ret_ty = Some(Ty::I64);
        caller.blocks[0].insts = vec![
            Inst::Call {
                dest: ValueId(1), target: Label(2), args: vec![ValueId(0)],
                dest_hi: None, dest_more: vec![],
            },
            Inst::CallIndirect {
                dest: ValueId(2), callee: ValueId(1), args: vec![], dicts: 0, pair: None,
            },
        ];
        let ret = |v| Some(Terminator::Return { lo: Some(ValueId(v)), hi: None, more: vec![] });
        caller.blocks[0].term = ret(2);
        let mut factory = MirFunc::new("make");
        factory.params = vec![ValueId(0)];
        factory.types = vec![Ty::I64, Ty::HeapRef];
        factory.ret_ty = Some(Ty::HeapRef);
        factory.blocks[0].insts.push(Inst::Alloc {
            dest: ValueId(1), kind: MirAllocKind::Fn { target: Label(3), operand: 1, mask: 0 },
            elems: vec![ValueId(0)], kinds: 1,
        });
        factory.blocks[0].term = ret(1);
        let mut target = MirFunc::new("get");
        target.params = vec![ValueId(0)];
        target.types = vec![Ty::I64];
        target.ret_ty = Some(Ty::I64);
        target.blocks[0].term = ret(0);
        [caller, factory, target].into_iter().enumerate().map(|(i, mir)| {
            NativeBody { name: mir.name.clone(), entry: Some(Label(i as u32 + 1)), mir }
        }).collect()
    }

    #[test]
    fn factory_result_requires_dispatch_and_only_its_origin_may_return_it() {
        let mut bodies = factory_bodies();
        let ret = |v| Some(Terminator::Return { lo: Some(ValueId(v)), hi: None, more: vec![] });
        let mut opts = Imports::default();
        opts.capture("--factory", "make", "invoke", "i64,i64").unwrap();
        let named = opts.functions.plan(&bodies, &opts.callbacks).unwrap();
        let labels = HashMap::from([(2, Callee {
            index: 1, result: Ty::HeapRef, high: None, option_tag: false,
        })]);
        let check = |bodies: &[NativeBody]| opts.callbacks.plan(bodies, &labels, &named);
        let plan = check(&bodies).unwrap();
        assert_eq!(plan[&(0, ValueId(1))], 0);
        assert_eq!(plan[&(1, ValueId(1))], 0);

        // The same value number in the caller is still a borrowed result.
        let block = &mut bodies[0].mir.blocks[0];
        block.term = ret(1);
        assert!(check(&bodies).unwrap_err().contains("handle escaped"));
        bodies[0].mir.blocks[0].term = ret(0);
        bodies[0].mir.blocks[0].insts.pop();
        assert!(check(&bodies).unwrap_err().contains("without a dispatch site"));
    }

    #[test]
    fn invocation_resolves_a_chain_of_forwarded_factory_results() {
        let mut bodies = factory_bodies();
        let mut opts = Imports::default();
        opts.capture("--factory", "make", "invoke", "i64,i64").unwrap();
        let mut labels = HashMap::from([(2, Callee {
            index: 1, result: Ty::HeapRef, high: None, option_tag: false,
        })]);
        for (label, name) in [(4, "configured"), (5, "preset")] {
            let mut wrapper = bodies[0].mir.clone();
            wrapper.name = name.into();
            wrapper.blocks[0].insts.truncate(1);
            wrapper.blocks[0].term = Some(Terminator::Return {
                lo: Some(ValueId(1)), hi: None, more: vec![],
            });
            wrapper.ret_ty = Some(Ty::HeapRef);
            labels.insert(label, Callee {
                index: bodies.len() as i64, result: Ty::HeapRef, high: None, option_tag: false,
            });
            bodies.push(NativeBody { name: name.into(), entry: Some(Label(label)), mir: wrapper });
            if let Inst::Call { target, .. } = &mut bodies[0].mir.blocks[0].insts[0] {
                *target = Label(label);
            }
            opts.capture("--factory", name, "invoke", "i64,i64").unwrap();
        }
        let named = opts.functions.plan(&bodies, &opts.callbacks).unwrap();
        let plan = opts.callbacks.plan(&bodies, &labels, &named).unwrap();
        for i in [0, 1, 3, 4] {
            assert_eq!(plan[&(i, ValueId(1))], 0);
        }
    }

    #[test]
    fn all_factory_paths_share_the_callers_dispatcher_with_or_without_a_phi() {
        use compiler::native_mir::{BlockId, MirAllocKind, MirBlock};
        for join in [false, true] {
            let mut bodies = factory_bodies();
            let caller = &mut bodies[0].mir;
            caller.params.push(ValueId(3));
            caller.types.push(Ty::Bool);
            if let Inst::Call { args, .. } = &mut caller.blocks[0].insts[0] {
                args.push(ValueId(3));
            }
            let ret = |v| Some(Terminator::Return { lo: Some(ValueId(v)), hi: None, more: vec![] });
            let make = &mut bodies[1].mir;
            make.params.push(ValueId(2));
            make.types.extend([Ty::Bool, Ty::HeapRef]);
            let mut left = MirBlock::new(BlockId(1));
            left.insts = std::mem::take(&mut make.blocks[0].insts);
            left.term = ret(1);
            let mut right = MirBlock::new(BlockId(2));
            right.insts.push(Inst::Alloc {
                dest: ValueId(3), kind: MirAllocKind::Fn { target: Label(4), operand: 2, mask: 0 },
                elems: vec![ValueId(0), ValueId(0)], kinds: 5,
            });
            right.term = ret(3);
            make.blocks[0].term = Some(Terminator::Br {
                cond: ValueId(2), taken: left.id, not_taken: right.id,
            });
            make.blocks.extend([left, right]);
            if join {
                let mut end = MirBlock::new(BlockId(3));
                make.types.push(Ty::HeapRef);
                end.insts.push(Inst::Phi {
                    dest: ValueId(4), ty: Ty::HeapRef,
                    args: vec![(BlockId(1), ValueId(1)), (BlockId(2), ValueId(3))],
                });
                end.term = ret(4);
                for b in &mut make.blocks[1..] {
                    b.term = Some(Terminator::Jump { dest: end.id });
                }
                make.blocks.push(end);
            }
            let mut other = bodies[2].mir.clone();
            other.name = "other".into();
            other.types.push(Ty::I64);
            other.params.push(ValueId(1));
            bodies.push(NativeBody { name: other.name.clone(), entry: Some(Label(4)), mir: other });
            let mut opts = Imports::default();
            opts.capture("--factory", "make", "invoke", "i64,i64").unwrap();
            let mut named = opts.functions.plan(&bodies, &opts.callbacks).unwrap();
            let labels = HashMap::from([(2, Callee {
                index: 1, result: Ty::HeapRef, high: None, option_tag: false,
            })]);
            let plan = opts.callbacks.plan(&bodies, &labels, &named).unwrap();
            assert_eq!(plan[&(1, ValueId(1))], 0);
            assert_eq!(plan[&(1, ValueId(3))], 0);
            if join { assert_eq!(plan[&(1, ValueId(4))], 0); }
            // A smaller allocation need not have the representative layout,
            // but it must be invokable through the same dispatcher.
            let small = named.capture(1, ValueId(1)).unwrap();
            named.captures[small].dispatcher = opts.callbacks.dispatcher("wrong", "i64,i64").unwrap();
            assert!(opts.callbacks.plan(&bodies, &labels, &named)
                .unwrap_err().contains("conflicting callback"));
        }
    }
}
