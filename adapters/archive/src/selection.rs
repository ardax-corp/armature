use compiler::native_mir::{MirAllocKind, MirInst, NativeBody};
use std::collections::{HashMap, HashSet};

pub(crate) fn select(
    bodies: Vec<NativeBody>,
    names: &str,
    imports: Option<&HashSet<u32>>,
) -> Result<Vec<NativeBody>, String> {
    let mut order = HashMap::new();
    for (index, name) in names.split(',').enumerate() {
        if name.is_empty() || order.insert(name, index).is_some() {
            return Err(format!("empty or repeated function name {name:?}"));
        }
    }
    let mut roots = vec![None; order.len()];
    let mut labels = HashMap::new();
    for (i, body) in bodies.iter().enumerate() {
        if let Some(&slot) = order.get(body.name.as_str()) {
            if roots[slot].replace(i).is_some() {
                return Err(format!("ambiguous function {:?}", body.name));
            }
        }
        if imports.is_some() && let Some(label) = body.entry {
            if labels.insert(label.0, i).is_some() {
                return Err(format!("duplicate MIR entry label {}", label.0));
            }
        }
    }
    // Taking a body marks it visited before inspecting its calls. The output
    // doubles as a FIFO worklist, including for mutually recursive functions.
    let mut bodies: Vec<_> = bodies.into_iter().map(Some).collect();
    let mut selected = Vec::with_capacity(roots.len());
    for (name, root) in names.split(',').zip(roots) {
        let i = root.ok_or_else(|| format!("missing function {name:?}"))?;
        selected.push(bodies[i].take().unwrap());
    }
    if let Some(imports) = imports {
        let mut pending = Vec::new();
        let mut next = 0;
        while next < selected.len() {
            let body = &selected[next];
            for inst in body.mir.blocks.iter().flat_map(|block| &block.insts) {
                // A function value names its body at construction. Calls
                // through a parameter alone carry no static target label.
                let target = match inst {
                    MirInst::Call { target, .. }
                    | MirInst::Alloc { kind: MirAllocKind::Fn { target, .. }, .. } => target,
                    _ => continue,
                };
                if imports.contains(&target.0) {
                    continue;
                }
                let index = labels.get(&target.0).ok_or_else(|| {
                    format!("missing MIR dependency {} in {:?}", target.0, body.name)
                })?;
                if let Some(callee) = bodies[*index].take() {
                    if callee.name.is_empty() || callee.name.contains([',', '\0', '\n', '\r']) {
                        return Err(format!("unsupported callee name {:?}", callee.name));
                    }
                    pending.push(callee);
                }
            }
            selected.append(&mut pending);
            next += 1;
        }
    }
    Ok(selected)
}
