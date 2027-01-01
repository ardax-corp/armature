// Compile one workload with Cranelift for scripts/bench-compare.sh.
// Arguments are WORKLOAD ROUNDS OUTPUT. Print nanoseconds per build, then
// the resident memory before compilation and its growth in KiB.
mod build;
mod workloads;

use build::Workload;
use cranelift_codegen::isa::{self, TargetIsa};
use cranelift_codegen::settings::{self, Configurable};
use cranelift_codegen::Context;
use cranelift_module::{default_libcall_names, Linkage, Module};
use cranelift_object::{ObjectBuilder, ObjectModule};
use std::hint::black_box;
use std::sync::Arc;
use std::time::Instant;

fn object(isa: &Arc<dyn TargetIsa>, workload: &Workload) -> Vec<u8> {
    let mut builder = ObjectBuilder::new(isa.clone(), "workload", default_libcall_names()).unwrap();
    builder.unwind_info(true);
    let mut module = ObjectModule::new(builder);
    let mut ids = Vec::new();
    for f in &workload.functions {
        let linkage = if f.name == "run" { Linkage::Export } else { Linkage::Local };
        ids.push(module.declare_function(&f.name, linkage, &f.body.signature).unwrap());
    }
    let mut context = Context::new();
    for (f, id) in workload.functions.iter().zip(ids) {
        // Compilation consumes the function, so each round needs a copy.
        context.func.clone_from(&f.body);
        module.define_function(id, &mut context).unwrap();
        context.clear();
    }
    module.finish().emit().unwrap()
}

/// Callgrind counts only what happens below this function.
#[no_mangle]
#[inline(never)]
extern "C" fn measured_build(isa: &Arc<dyn TargetIsa>, workload: &Workload, out: &mut Vec<u8>) {
    *out = black_box(object(isa, workload));
}

fn status(key: &str) -> u64 {
    let text = std::fs::read_to_string("/proc/self/status").unwrap();
    let line = text.lines().find(|line| line.starts_with(key)).unwrap();
    line.split_whitespace().nth(1).unwrap().parse().unwrap()
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    let [_, name, rounds, output] = &args[..] else {
        panic!("expected WORKLOAD ROUNDS OUTPUT");
    };
    let rounds: u32 = rounds.parse().unwrap();
    let mut flags = settings::builder();
    for (key, value) in [("opt_level", "speed"), ("is_pic", "true"), ("enable_verifier", "false"), ("unwind_info", "true")] {
        flags.set(key, value).unwrap();
    }
    let isa = isa::lookup_by_name("x86_64-unknown-linux-gnu").unwrap().finish(settings::Flags::new(flags)).unwrap();
    let workload = workloads::workload(name, isa.frontend_config());
    // Forget the peak of start-up and input construction.
    let _ = std::fs::write("/proc/self/clear_refs", "5");
    let before = status("VmHWM:");
    let first = object(&isa, &workload);
    let growth = status("VmHWM:") - before;
    let mut bytes = Vec::new();
    let start = Instant::now();
    for _ in 0..rounds {
        measured_build(&isa, &workload, &mut bytes);
    }
    let elapsed = start.elapsed().as_nanos() / u128::from(rounds.max(1));
    assert!(rounds == 0 || bytes == first, "output changed between builds");
    std::fs::write(output, first).unwrap();
    println!("build {elapsed}\nbefore {before}\ngrowth {growth}");
}
