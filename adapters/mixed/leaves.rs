//! Experimental package-only integration, built in an isolated compiler tree.
use super::*;
use armature_select::projected_prefix as prefix;

// The Coil wrapper checks SP after reserving its frame and outgoing args.
// Keep at least half the 64 KiB between its stack limit and the guard free.
// The provider counts transient SP changes and the x86 call return address.
pub(super) const PRIVATE_STACK_BUDGET: usize = 32 * 1024;

pub(super) fn prepare(plan: &Plan, bodies: &[NativeBody], entry: &AotEntryPoints, triple: &str) -> HashMap<usize, armature_select::SelectedBody> {
    let mut result = HashMap::default();
    let Ok(request) = std::env::var("COIL_ARMATURE_LEAVES") else { return result };
    if request.is_empty() {
        return result;
    }
    let automatic = request == "*";
    let audit = automatic && std::env::var("COIL_ARMATURE_AUDIT").as_deref() == Ok("1");
    let arch = match triple {
        "x86_64-unknown-linux-gnu" => "x86_64",
        "aarch64-unknown-linux-gnu" => "aarch64",
        _ => {
            eprintln!("armature: skipping unsupported target {triple}");
            if audit { eprintln!("armature: audit {} unsupported target", plan.compile.len()); }
            return result;
        }
    };
    if entry.debug.is_some() || plan.stops.is_some() || plan.probes || plan.count_spills || plan.cow_sites.is_some() {
        eprintln!("armature: skipping debug or instrumented package");
        if audit { eprintln!("armature: audit {} debug or instrumented package", plan.compile.len()); }
        return result;
    }
    // Count only the first refusal for each body. A batch failure declines
    // every remaining candidate, even if some individual bodies were valid.
    let mut counts = std::collections::BTreeMap::<String, usize>::new();
    let mut decline = |name: Option<&str>, reason: &str, count: usize| {
        if let Some(name) = name {
            if !automatic { eprintln!("armature: fallback {name} ({reason})"); }
        } else {
            eprintln!("armature: fallback ({reason})");
        }
        if audit && count != 0 {
            if let Some(n) = counts.get_mut(reason) {
                *n += count;
            } else {
                counts.insert(reason.to_owned(), count);
            }
        }
    };
    let mut requested: HashSet<_> = request.split(',').filter(|s| !s.is_empty()).collect();
    let mut candidates = Vec::new();
    for &i in &plan.compile {
        let name = &bodies[i].name;
        if !automatic && !requested.remove(name.as_str()) {
            continue;
        }
        // The wrapper owns the incoming convention and GC safepoint.
        // A program-wide pin set can include pure arithmetic when unrelated
        // code uses COW. The provider rejects all actual pin operations.
        if plan.steps.contains_key(&i) || plan.runtime_reach.contains(&i) {
            decline(Some(name), "generator or runtime dependency", 1);
            continue;
        }
        if plan.drop_polls.contains(&i) {
            decline(Some(name), "drop polling", 1);
            continue;
        }
        if needs_loop_poll(plan, i, &bodies[i].mir) {
            decline(Some(name), "loop polling", 1);
            continue;
        }
        let f = &bodies[i].mir;
        if let Some(last) = prefix(f).last() {
            if plan.may_gc.contains(&i) {
                decline(Some(name), "prefix requires GC support", 1);
                continue;
            }
            if plan.tail_sites.get(&i).is_some_and(|s| s.contains(&f.entry)) {
                decline(Some(name), "entry tail transfer", 1);
                continue;
            }
            // A projected prefix ends with either a call or a borrowed
            // read. The provider rejects a mixture of the two.
            if matches!(last, MirInst::Call { .. }) && !ordinary_calls(plan, bodies, i) {
                decline(Some(name), "call requirements", 1);
                continue;
            }
        }
        candidates.push(i);
    }
    if !automatic {
        for name in request.split(',').filter(|name| requested.remove(name)) {
            eprintln!("armature: no compiled body named {name}");
        }
    }
    match armature_select::compile_projected_bodies(bodies, &candidates, arch, true) {
        Ok(leaves) if leaves.len() == candidates.len() => {
            for (i, leaf) in candidates.into_iter().zip(leaves) {
                match leaf {
                    Ok(selected) if selected.leaf.code.stack_bytes <= PRIVATE_STACK_BUDGET => {
                        if selected.enum_tag.is_some() {
                            eprintln!("armature: projected {} (enum tag)", bodies[i].name);
                        }
                        if let Some(inputs) = &selected.inputs {
                            eprintln!("armature: continuation {} (calls {}, inputs {})",
                                bodies[i].name, leading_calls(&bodies[i].mir).count(), inputs.len());
                        }
                        result.insert(i, selected);
                    }
                    Ok(_) => decline(Some(&bodies[i].name), "frame budget", 1),
                    Err(why) => decline(Some(&bodies[i].name), &why, 1),
                }
            }
        }
        Ok(_) => decline(None, "unexpected result count", candidates.len()),
        Err(why) => decline(None, &why, candidates.len()),
    }
    for (reason, count) in counts {
        eprintln!("armature: audit {count} {}", reason.replace(['\r', '\n'], " "));
    }
    if automatic {
        eprintln!("armature: selected {} of {} package bodies", result.len(), plan.compile.len());
    }
    result
}

fn leading_calls(f: &MirFunc) -> impl Iterator<Item = &MirInst> {
    prefix(f).iter().filter(|op| matches!(op, MirInst::Call { .. }))
}

// The wrapper keeps Coil's own calls and bail paths. Decline any callee
// that needs special ownership or collection machinery.
fn ordinary_calls(plan: &Plan, bodies: &[NativeBody], i: usize) -> bool {
    let f = &bodies[i].mir;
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
pub(super) fn signature(module: &impl Module, f: &MirFunc, selected: &armature_select::SelectedBody) -> Signature {
    let checked = !selected.leaf.sites.is_empty();
    let mut sig = impl_signature(module, f, false, false);
    sig.params.clear();
    let inputs = selected.inputs.as_deref().unwrap_or(&f.params);
    sig.params.extend(inputs.iter().map(|&id| {
        let ty = f.ty(id);
        AbiParam::new(if selected.enum_tag == Some(id) { types::I64 } else if ty == MirTy::Bool { types::I32 } else { cl_ty(ty) })
    }));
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
    // Keep every leading call or borrowed read, even if the private body ignores its result.
    pub(super) fn call_leaf(&mut self, f: &MirFunc, leaf: cranelift_codegen::ir::FuncRef, selected: &armature_select::SelectedBody) -> Result<(), String> {
        let sites = &selected.leaf.sites;
        // The wrapper has no array views. Reuse its aligned scratch slot
        // for exactly the fields that do not fit in the private return ABI.
        let slots = armature_select::package_output_words(f, !sites.is_empty());
        self.b.func.sized_stack_slots[self.view_slot].size = 8 * slots as u32;
        let entry = self.b.current_block().expect("leaf entry");
        let mut args = self.b.block_params(entry).to_vec();
        let inputs = selected.inputs.as_deref().unwrap_or(&f.params);
        self.pinned = true;
        if selected.inputs.is_some() {
            for (&id, &value) in f.params.iter().zip(&args) {
                self.set(f, id, value);
            }
        }
        self.entry_checks(self.body_index.is_some_and(|i| self.plan.may_gc.contains(&i)));
        if selected.inputs.is_some() {
            for inst in prefix(f) {
                self.at(Some(f.op_loc(inst.dest())));
                match inst {
                    // This straight-line prefix has no cached storage views.
                    // Use Coil's nonallocating helpers for all array layouts,
                    // preserving bounds failures at the original read site.
                    MirInst::Index { dest, array, index, .. } => {
                        let a = self.get(f, *array);
                        let i = self.get(f, *index);
                        let word = self.index_helper(a, i);
                        self.set_word(f, *dest, word);
                    }
                    MirInst::ArrayLen { dest, array } => {
                        let a = self.get(f, *array);
                        let call = self.b.ins().call(self.len, &[a]);
                        let len = self.b.inst_results(call)[0];
                        self.set(f, *dest, len);
                    }
                    _ => self.inst(f, inst)?,
                }
            }
            // All failing paths have branched to bail. Only verified
            // scalar inputs cross the private ABI on the successful path.
            args.clear();
            args.extend(inputs.iter().map(|&id| self.get(f, id)));
        }
        for (arg, &id) in args.iter_mut().zip(inputs) {
            if selected.enum_tag == Some(id) {
                // Match the normal terminator's line without assigning a
                // runtime instruction site to a failed tag validation.
                self.at(None);
                self.src_at(f.term_loc(f.entry));
                *arg = self.enum_tag(*arg);
            } else if f.ty(id) == MirTy::Bool {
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
            self.check_status(f, sites, low, reason, None);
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
    pub(super) fn check_status(&mut self, f: &MirFunc, sites: &[ValueId], dest: cranelift_codegen::ir::Value, reason: cranelift_codegen::ir::Value, original: Option<&[ValueId]>) {
        // Extracted blocks have dense IDs. Compare against the private
        // destination but report the source site from the enclosing body.
        let source = |id: ValueId| original.map_or(id, |ids| ids[id.index()]);
        const _: () = assert!(TRAP_OVERFLOW == 1 && TRAP_DIV_ZERO == 2
            && TRAP_NEGATIVE_EXPONENT == 3 && TRAP_SHIFT == 4);
        let success = self.b.create_block();
        let failure = self.b.create_block();
        self.b.ins().brif(reason, failure, &[], success, &[]);
        self.b.set_cold_block(failure);
        self.b.switch_to_block(failure);
        self.at(Some(f.op_loc(source(sites[0]))));
        let first = self.site();
        let mut site = self.b.ins().iconst(types::I64, first);
        for &id in &sites[1..] {
            self.at(Some(f.op_loc(source(id))));
            let index = self.site();
            let current = self.b.ins().iconst(types::I64, index);
            let matches = self.b.ins().icmp_imm_u(IntCC::Equal, dest, i64::from(id.0));
            site = self.b.ins().select(matches, current, site);
        }
        self.b.ins().jump(self.bail, &[reason.into(), site.into()]);
        self.b.switch_to_block(success);
    }
}
