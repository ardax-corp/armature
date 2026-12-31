//! Scalar callbacks borrow opaque handles. Prove each handle's role on
//! the original MIR before encoding any of them as ordinary I64 values.
use super::{Callee, Group, Inst, NativeBody, Ty, ValueId, owning, scalar};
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

// Maps a selected body and original MIR parameter to its typed import.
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

impl Bindings {
    pub fn is_empty(&self) -> bool { self.functions.is_empty() }

    pub fn add(&mut self, function: &str, position: &str, symbol: &str, signature: &str)
        -> Result<(), String>
    {
        if [function, symbol].iter().any(|name| name.is_empty() || name.starts_with("--")
            || name.contains([',', '\0', '\n', '\r']))
        {
            return Err("invalid callback function or symbol".into());
        }
        let index = position.parse::<usize>().map_err(|_| "invalid callback index")?;
        if self.functions.get(function).is_some_and(|map| map.contains_key(&index)) {
            return Err(format!("duplicate callback binding for {function} {index}"));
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
        self.functions.entry(function.into()).or_default().insert(index, id);
        Ok(())
    }

    pub(super) fn plan(
        &self, bodies: &[NativeBody], labels: &HashMap<u32, Callee>, group: &mut Group,
    ) -> Result<Plan, String> {
        let mut params = HashMap::new();
        let mut slots = Vec::new();
        let mut seen = HashSet::new();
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
        }
        if seen.len() != self.functions.len() {
            return Err("unused callback binding (expected a selected HeapRef parameter)".into());
        }

        let mut pending = Vec::new();
        for (i, body) in bodies.iter().enumerate() {
            let f = &body.mir;
            let handle = |v| f.ty(v) == Ty::HeapRef;
            for block in &f.blocks {
                for inst in &block.insts {
                    if inst.dests().any(handle) {
                        return Err(format!("{}: expected callback handles only in parameters", body.name));
                    }
                    match inst {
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
                        Inst::Call { target, args, .. } => {
                            let j = labels.get(&target.0).ok_or("missing call target")?.index as usize;
                            let callee = &bodies[j].mir;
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
        // Reuse the slot map for emission. Repeated invocations and relay
        // declarations sharing a contract need just one import.
        let first = (group.words[5] + group.words[6]) as usize;
        for slot in params.values_mut() {
            *slot = first + slots[*slot].resolved
                .ok_or("unbound callback parameter without a dispatch site")?;
        }
        for sig in &self.dispatchers {
            let args = sig.params.iter().copied().map(scalar).collect::<Result<Vec<_>, _>>()?;
            group.import(&sig.name, scalar(sig.result)?, &args)?;
        }
        Ok(params)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use super::super::{CALL, Imports, MirFunc, Terminator};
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
}
