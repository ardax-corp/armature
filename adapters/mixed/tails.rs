//! Optional package-only scalar return blocks. All control flow, object
//! lifetimes, cancellation, GC and drop polling stay in the host function.
use super::*;

pub(super) fn target(plan: &Plan, entry: &AotEntryPoints, triple: &str) -> Option<&'static str> {
    if std::env::var("COIL_ARMATURE_TAILS").as_deref() != Ok("1")
        || entry.debug.is_some() || plan.stops.is_some() || plan.probes
        || plan.cow_sites.is_some() || plan.count_spills
    {
        return None;
    }
    match triple {
        "x86_64-unknown-linux-gnu" => Some("x86_64"),
        "aarch64-unknown-linux-gnu" => Some("aarch64"),
        _ => None,
    }
}

pub(super) struct Tail<F> {
    function: F,
    pub start: usize,
    inputs: Vec<ValueId>,
    sites: Vec<ValueId>,
    original: Vec<ValueId>,
    bytes: usize,
}

type Installed = HashMap<usize, Vec<(BlockId, Tail<FuncId>)>>;
pub(super) type Local = HashMap<BlockId, Tail<FuncRef>>;

// Bound transient MIR across functions. Only the call metadata is retained
// until the host lowers the corresponding function.
pub(super) fn install(
    module: &mut impl Module, plan: &Plan, bodies: &[NativeBody],
) -> Result<Installed, String> {
    let mut installed = Installed::default();
    let Some(arch) = plan.armature_tail_arch else { return Ok(installed) };
    for chunk in plan.compile.chunks(64) {
        let mut kernels = Vec::new();
        let mut metadata = Vec::new();
        for &i in chunk {
            if plan.leaves.contains_key(&i) || plan.steps.contains_key(&i)
                || plan.runtime_reach.contains(&i) || plan.pair_ops.contains_key(&i)
            {
                continue;
            }
            let Ok(tails) = armature_select::return_tails(&bodies[i], 4) else { continue };
            for tail in tails {
                if plan.tail_sites.get(&i).is_some_and(|s| s.contains(&tail.block)) {
                    continue;
                }
                metadata.push((i, tail.block, tail.start, tail.inputs, tail.original));
                kernels.push(tail.body);
            }
        }
        if kernels.is_empty() { continue; }
        let ids: Vec<_> = (0..kernels.len()).collect();
        let leaves = match armature_select::compile_package_results(&kernels, &ids, arch, true) {
            Ok(leaves) if leaves.len() == kernels.len() => leaves,
            Ok(_) => return Err("armature: wrong return kernel count".into()),
            Err(why) => {
                eprintln!("armature: return block fallback ({why})");
                continue;
            }
        };
        for ((i, block, start, inputs, original), leaf) in metadata.into_iter().zip(leaves) {
            let Ok(leaf) = leaf else { continue };
            if leaf.code.stack_bytes > leaves::PRIVATE_STACK_BUDGET { continue; }
            let f = &bodies[i].mir;
            let abi = |ty| AbiParam::new(if ty == MirTy::Bool { types::I32 } else { types::I64 });
            let mut sig = module.make_signature();
            sig.params.extend(inputs.iter().map(|&id| abi(f.ty(id))));
            if leaf.sites.is_empty() {
                sig.returns.push(abi(f.ret_ty.unwrap()));
            } else {
                sig.returns.extend([AbiParam::new(types::I64); 2]);
            }
            let function = module.declare_anonymous_function(&sig).map_err(|e| format!("armature: {e:?}"))?;
            module.define_function_bytes(function, leaf.code.align, &leaf.code.bytes, &[])
                .map_err(|e| format!("armature: {e:?}"))?;
            let tail = Tail { function, start, inputs, sites: leaf.sites, original, bytes: leaf.code.bytes.len() };
            installed.entry(i).or_default().push((block, tail));
        }
    }
    Ok(installed)
}

pub(super) fn local(
    module: &mut impl Module, func: &mut cranelift_codegen::ir::Function,
    installed: &mut Installed, i: usize,
) -> Option<Box<Local>> {
    let tails = installed.remove(&i)?;
    Some(Box::new(tails.into_iter().map(|(block, tail)| {
        let function = module.declare_func_in_func(tail.function, func);
        (block, Tail { function, start: tail.start, inputs: tail.inputs, sites: tail.sites, original: tail.original, bytes: tail.bytes })
    }).collect()))
}

impl Lower<'_> {
    pub(super) fn call_return_tail(&mut self, f: &MirFunc, block: BlockId, tail: Tail<FuncRef>) {
        let mut args = Vec::with_capacity(tail.inputs.len());
        for id in tail.inputs {
            let value = self.get(f, id);
            args.push(if f.ty(id) == MirTy::Bool {
                let truth = self.b.ins().icmp_imm_u(IntCC::NotEqual, value, 0);
                self.b.ins().uextend(types::I32, truth)
            } else { value });
        }
        let call = self.b.ins().call(tail.function, &args);
        let mut result = self.b.inst_results(call)[0];
        if !tail.sites.is_empty() {
            let reason = self.b.inst_results(call)[1];
            self.check_status(f, &tail.sites, result, reason, Some(&tail.original));
        } else if f.ret_ty == Some(MirTy::Bool) {
            let bit = self.b.ins().band_imm_u(result, 1);
            result = self.b.ins().uextend(types::I64, bit);
        }
        let Some(Terminator::Return { lo: Some(dest), .. }) = &f.block(block).term else { unreachable!() };
        self.set(f, *dest, result);
        eprintln!("armature: return tail {} block {} ({} bytes)", f.name, block.index(), tail.bytes);
    }
}
