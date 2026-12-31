//! Experimental package-only integration, built in an isolated compiler tree.
use super::*;

pub(super) fn prepare(plan: &Plan, bodies: &[NativeBody], entry: &AotEntryPoints, triple: &str) -> HashMap<usize, armature_select::Leaf> {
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
    let requested: HashSet<_> = request.split(',').collect();
    let mut candidates = Vec::new();
    for &i in &plan.compile {
        let name = &bodies[i].name;
        if !requested.contains(name.as_str()) {
            continue;
        }
        // The wrapper owns the incoming convention and GC safepoint.
        // A program-wide pin set can include pure arithmetic when unrelated
        // code uses COW. The provider rejects all actual pin operations.
        if plan.steps.contains_key(&i) || plan.runtime_reach.contains(&i) {
            eprintln!("armature: fallback {name} (generator or runtime dependency)");
            continue;
        }
        // Coil checks the stack in the wrapper. Bound the additional
        // unchecked scalar frame until the provider returns frame sizes.
        // Each spill is one word, with no calls or local stack objects.
        if bodies[i].mir.types.len() > 1024 {
            eprintln!("armature: fallback {name} (frame budget)");
            continue;
        }
        candidates.push(i);
    }
    if candidates.is_empty() {
        return result;
    }
    match armature_select::compile_leaves(bodies, &candidates, arch, true) {
        Ok(leaves) if leaves.len() == candidates.len() => {
            for (i, leaf) in candidates.into_iter().zip(leaves) {
                match leaf {
                    Ok(leaf) => { result.insert(i, leaf); }
                    Err(why) => eprintln!("armature: fallback {} ({why})", bodies[i].name),
                }
            }
        }
        Ok(_) => eprintln!("armature: fallback (unexpected result count)"),
        Err(why) => eprintln!("armature: fallback ({why})"),
    }
    result
}
