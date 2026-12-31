//! Experimental package-only integration, built in an isolated compiler tree.
use super::*;
use armature_select::continuation_prefix as prefix;

// The Coil wrapper checks SP after reserving its frame and outgoing args.
// Keep at least half the 64 KiB between its stack limit and the guard free.
// The provider counts transient SP changes and the x86 call return address.
const PRIVATE_STACK_BUDGET: usize = 32 * 1024;

pub(super) fn prepare(plan: &Plan, bodies: &[NativeBody], entry: &AotEntryPoints, triple: &str) -> HashMap<usize, armature_select::PackageLeaf> {
    let mut result = HashMap::default();
    let Ok(request) = std::env::var("COIL_ARMATURE_LEAVES") else { return result };
    if request.is_empty() {
        return result;
    }
    let arch = match triple {
        "x86_64-unknown-linux-gnu" => "x86_64",
        "aarch64-unknown-linux-gnu" => "aarch64",
        _ => {
            eprintln!("armature: skipping unsupported target {triple}");
            return result;
        }
    };
    if entry.debug.is_some() || plan.stops.is_some() || plan.probes || plan.count_spills || plan.cow_sites.is_some() {
        eprintln!("armature: skipping debug or instrumented package");
        return result;
    }
    let automatic = request == "*";
    let mut requested: HashSet<_> = request.split(',').filter(|s| !s.is_empty()).collect();
    let mut candidates = Vec::new();
    let mut continuations = Vec::new();
    for &i in &plan.compile {
        let name = &bodies[i].name;
        if !automatic && !requested.remove(name.as_str()) {
            continue;
        }
        // The wrapper owns the incoming convention and GC safepoint.
        // A program-wide pin set can include pure arithmetic when unrelated
        // code uses COW. The provider rejects all actual pin operations.
        if plan.steps.contains_key(&i) || plan.runtime_reach.contains(&i) {
            if !automatic { eprintln!("armature: fallback {name} (generator or runtime dependency)"); }
            continue;
        }
        if plan.drop_polls.contains(&i) {
            if !automatic { eprintln!("armature: fallback {name} (drop polling)"); }
            continue;
        }
        if needs_loop_poll(plan, i, &bodies[i].mir) {
            if !automatic { eprintln!("armature: fallback {name} (loop polling)"); }
            continue;
        }
        if prefix(&bodies[i].mir).is_empty() {
            candidates.push(i);
        } else if ordinary_calls(plan, bodies, i) {
            continuations.push(i);
        } else if !automatic {
            eprintln!("armature: fallback {name} (call requirements)");
        }
    }
    if !automatic {
        for name in request.split(',').filter(|name| requested.remove(name)) {
            eprintln!("armature: no compiled body named {name}");
        }
    }
    for (indices, compile) in [
        (candidates, armature_select::compile_package_results as Provider),
        (continuations, armature_select::compile_package_continuations as Provider),
    ] {
        if indices.is_empty() { continue; }
        match compile(bodies, &indices, arch, true) {
            Ok(leaves) if leaves.len() == indices.len() => {
                for (i, leaf) in indices.into_iter().zip(leaves) {
                    match leaf {
                        Ok(leaf) if leaf.code.stack_bytes <= PRIVATE_STACK_BUDGET => {
                            let count = leading_calls(&bodies[i].mir).count();
                            if count != 0 {
                                eprintln!("armature: continuation {} ({count} leading calls)", bodies[i].name);
                            }
                            result.insert(i, leaf);
                        }
                        Ok(_) if automatic => {}
                        Ok(_) => eprintln!("armature: fallback {} (frame budget)", bodies[i].name),
                        Err(_) if automatic => {}
                        Err(why) => eprintln!("armature: fallback {} ({why})", bodies[i].name),
                    }
                }
            }
            Ok(_) => eprintln!("armature: fallback (unexpected result count)"),
            Err(why) => eprintln!("armature: fallback ({why})"),
        }
    }
    if automatic {
        eprintln!("armature: selected {} of {} package bodies", result.len(), plan.compile.len());
    }
    result
}

type Provider = fn(&[NativeBody], &[usize], &str, bool)
    -> Result<Vec<Result<armature_select::PackageLeaf, String>>, String>;

fn leading_calls(f: &MirFunc) -> impl Iterator<Item = &MirInst> {
    prefix(f).iter().filter(|op| matches!(op, MirInst::Call { .. }))
}

// The wrapper keeps Coil's own calls and bail paths. Decline any site
// that needs special ownership, tail transfer or collection machinery.
fn ordinary_calls(plan: &Plan, bodies: &[NativeBody], i: usize) -> bool {
    let f = &bodies[i].mir;
    if plan.may_gc.contains(&i) || plan.tail_sites.get(&i).is_some_and(|s| s.contains(&f.entry)) {
        return false;
    }
    for inst in leading_calls(f) {
        let MirInst::Call { target, args, .. } = inst else { return false };
        let Some(&id) = plan.by_label.get(target) else { return false };
        if plan.compile.binary_search(&id).is_err() || plan.steps.contains_key(&id)
            || plan.drops.contains(&id) || plan.runtime_reach.contains(&id)
            || plan.may_gc.contains(&id) || plan.pair_ops.contains_key(&id)
            || plan.pair_access.contains_key(target)
        {
            return false;
        }
        let g = &bodies[id].mir;
        let results = g.ret_ty.into_iter().chain(g.ret_hi_ty).chain(g.ret_more_tys.iter().copied());
        if !args.iter().map(|&v| f.ty(v)).eq(g.params.iter().map(|&v| g.ty(v)))
            || !inst.dests().map(|v| f.ty(v)).eq(results)
        {
            return false;
        }
    }
    true
}

fn private_params(f: &MirFunc) -> impl Iterator<Item = ValueId> + '_ {
    f.params.iter().copied().chain(leading_calls(f).flat_map(MirInst::dests))
}

// Entry checks cannot replace a poll on a backedge. Use the same
// cancellation and collector analyses as Lower::body. A loop without
// allocating instructions needs no extra GC safepoint in a scalar body.
fn needs_loop_poll(plan: &Plan, i: usize, f: &MirFunc) -> bool {
    let cancel = plan.speculative.contains(&i);
    let gc = plan.may_gc.contains(&i);
    if !(cancel || gc || plan.stills) || !f.blocks.iter().any(|b| {
        b.term.as_ref().is_some_and(|t| t.successors().any(|dest| dest.index() <= b.id.index()))
    }) {
        return false;
    }
    (cancel && !compiler::native_mir::spin_headers(f).is_empty())
        || (plan.stills && !compiler::native_mir::long_headers(f).is_empty())
        || (gc && !loop_facts(f, &f.preds(), true, false).gc_headers.is_empty())
}

// The private entry follows the target's scalar C ABI. Coil callers still
// see the original signature, including its word-sized boolean convention.
pub(super) fn signature(module: &impl Module, f: &MirFunc, checked: bool) -> Signature {
    let mut sig = impl_signature(module, f, false, false);
    sig.params.extend(leading_calls(f).flat_map(MirInst::dests)
        .map(|id| AbiParam::new(cl_ty(f.ty(id)))));
    for (arg, id) in sig.params.iter_mut().zip(private_params(f)) {
        if f.ty(id) == MirTy::Bool {
            *arg = AbiParam::new(types::I32);
        }
    }
    if f.ret_hi_ty.is_some() {
        // Only two words travel in registers, including F64 bits.
        sig.returns.truncate(2);
        sig.returns[0] = AbiParam::new(types::I64);
        sig.returns[1] = AbiParam::new(types::I64);
        if armature_select::package_output_words(f, checked) != 0 {
            sig.params.push(AbiParam::new(types::I64));
        }
    } else if checked {
        sig.returns[0] = AbiParam::new(types::I64);
        sig.returns.push(AbiParam::new(types::I64));
    } else if f.ret_ty == Some(MirTy::Bool) {
        sig.returns[0] = AbiParam::new(types::I32);
    }
    sig
}

impl Lower<'_> {
    // Keep leading calls in the original wrapper. The private body sees
    // the original parameters followed by each result in MIR field order.
    pub(super) fn call_leaf(&mut self, f: &MirFunc, leaf: cranelift_codegen::ir::FuncRef, sites: &[ValueId]) -> Result<(), String> {
        // The wrapper has no array views. Reuse its aligned scratch slot
        // for exactly the fields that do not fit in the private return ABI.
        let slots = armature_select::package_output_words(f, !sites.is_empty());
        self.b.func.sized_stack_slots[self.view_slot].size = 8 * slots as u32;
        let entry = self.b.current_block().expect("leaf entry");
        let mut args = self.b.block_params(entry).to_vec();
        let initial = prefix(f);
        self.pinned = true;
        if !initial.is_empty() {
            for (&id, &value) in f.params.iter().zip(&args) {
                self.set(f, id, value);
            }
        }
        self.entry_checks(self.body_index.is_some_and(|i| self.plan.may_gc.contains(&i)));
        for inst in initial {
            self.at(Some(f.op_loc(inst.dest())));
            self.inst(f, inst)?;
            // Literal definitions are retained in the continuation. Only
            // call results need to cross the private ABI.
            if matches!(inst, MirInst::Const { .. }) { continue; }
            // self.call has already branched to the caller's bail block
            // on failure. Only a successful call supplies these values.
            args.extend(inst.dests().map(|id| self.get(f, id)));
        }
        for (arg, id) in args.iter_mut().zip(private_params(f)) {
            if f.ty(id) == MirTy::Bool {
                let truth = self.b.ins().icmp_imm_u(IntCC::NotEqual, *arg, 0);
                *arg = self.b.ins().uextend(types::I32, truth);
            }
        }
        if slots != 0 {
            args.push(self.b.ins().stack_addr(types::I64, self.view_slot, 0));
        }
        let call = self.b.ins().call(leaf, &args);
        let mut low = self.b.inst_results(call)[0];
        if !sites.is_empty() {
            let reason = self.b.inst_results(call)[1];
            self.check_status(f, sites, low, reason);
        }
        // A status failure carries a site ID, not a value. Interpret the
        // result bits and load the optional output only on the success edge.
        if f.ret_hi_ty.is_some() || !sites.is_empty() {
            low = self.coerce(low, self.ret);
        } else if f.ret_ty == Some(MirTy::Bool) {
            let bit = self.b.ins().band_imm_u(low, 1);
            low = self.b.ins().uextend(types::I64, bit);
        }
        if let Some(ty) = f.ret_hi_ty {
            // MIR verification bounds the width. Avoid a heap allocation
            // for every two-field return while rebuilding the outer ABI.
            let mut values = [low; 2 + compiler::native_mir::MAX_CALL_RET_MORE];
            let width = 2 + f.ret_more_tys.len();
            if sites.is_empty() {
                let word = self.b.inst_results(call)[1];
                values[1] = self.coerce(word, cl_ty(ty));
            }
            let stored = f.ret_hi_ty.into_iter().chain(f.ret_more_tys.iter().copied())
                .skip(usize::from(sites.is_empty()));
            for (i, field) in stored.enumerate() {
                values[width - slots + i] = self.b.ins().stack_load(types::I64, cl_ty(field), self.view_slot, 8 * i as i32);
            }
            self.leave();
            self.b.ins().return_(&values[..width]);
        } else {
            self.leave();
            self.b.ins().return_(&[low]);
        }
        self.finish_body(f)
    }

    // On error the low word is the failed MIR destination. The high word
    // carries the reason. Only the cold edge needs to resolve the site.
    fn check_status(&mut self, f: &MirFunc, sites: &[ValueId], dest: cranelift_codegen::ir::Value, reason: cranelift_codegen::ir::Value) {
        const _: () = assert!(TRAP_OVERFLOW == 1 && TRAP_DIV_ZERO == 2
            && TRAP_NEGATIVE_EXPONENT == 3 && TRAP_SHIFT == 4);
        let success = self.b.create_block();
        let failure = self.b.create_block();
        self.b.ins().brif(reason, failure, &[], success, &[]);
        self.b.set_cold_block(failure);
        self.b.switch_to_block(failure);
        self.at(Some(f.op_loc(sites[0])));
        let first = self.site();
        let mut site = self.b.ins().iconst(types::I64, first);
        for &id in &sites[1..] {
            self.at(Some(f.op_loc(id)));
            let index = self.site();
            let current = self.b.ins().iconst(types::I64, index);
            let matches = self.b.ins().icmp_imm_u(IntCC::Equal, dest, i64::from(id.0));
            site = self.b.ins().select(matches, current, site);
        }
        self.b.ins().jump(self.bail, &[reason.into(), site.into()]);
        self.b.switch_to_block(success);
    }
}
