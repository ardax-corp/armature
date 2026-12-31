//! Split the trusted leaf producer's packed machine code in request order.
//! ISA alignment applies to packed ranges. The host aligns each installed
//! function independently, so there is no alignment padding to copy here.

use crate::Leaf;

#[derive(Clone, Copy)]
pub(crate) struct Target {
    pub arch: &'static str,
    stride: usize,
}

// Both RV64 LP64D profiles emit uncompressed instructions.
pub(crate) const TARGETS: [Target; 4] = [
    Target { arch: "x86_64", stride: 1 },
    Target { arch: "aarch64", stride: 4 },
    Target { arch: "riscv64", stride: 4 },
    Target { arch: "riscv64+v", stride: 4 },
];

pub(crate) fn target(arch: &str) -> Result<Target, String> {
    TARGETS.into_iter().find(|t| t.arch == arch)
        .ok_or_else(|| format!("unsupported Linux leaf target {arch:?}"))
}

pub(crate) fn extract(
    mut bytes: Vec<u8>, target: Target, entries: &[(i64, i64)],
) -> Result<impl Iterator<Item = Leaf> + '_, String> {
    if entries.is_empty() || entries[0].0 != 0 || bytes.len() % target.stride != 0 {
        return Err(format!("invalid {} leaf batch boundary", target.arch));
    }
    // Check every boundary before copying any code into the result list.
    let mut previous = None;
    for (i, &(offset, stack)) in entries.iter().enumerate() {
        let start = usize::try_from(offset).map_err(|_| format!("missing leaf entry {i}"))?;
        if start >= bytes.len() || start % target.stride != 0 || previous.is_some_and(|p| p >= start) {
            return Err(format!("invalid {} leaf entry {i} at {start}", target.arch));
        }
        if usize::try_from(stack).is_err() || (target.arch == "x86_64" && stack < 8) {
            return Err(format!("invalid stack usage for leaf {i}: {stack}"));
        }
        previous = Some(start);
    }
    Ok(entries.iter().enumerate().map(move |(i, &(offset, stack))| {
        let end = entries.get(i + 1).map_or(bytes.len(), |&(next, _)| next as usize);
        let code = if entries.len() == 1 {
            std::mem::take(&mut bytes)
        } else {
            bytes[offset as usize..end].to_vec()
        };
        Leaf { bytes: code, align: 16, stack_bytes: stack as usize }
    }))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn packed_ranges_keep_exact_sizes_and_match_stack_metadata() {
        for t in TARGETS {
            let stride = t.stride;
            let bytes: Vec<_> = (0..(stride * 4) as u8).collect();
            let entries = [(0, 8), (stride as i64, 40), (3 * stride as i64, 16)];
            let leaves: Vec<_> = extract(bytes.clone(), t, &entries).unwrap().collect();
            assert_eq!(leaves[0].bytes, bytes[..stride]);
            assert_eq!(leaves[1].bytes, bytes[stride..3 * stride]);
            assert_eq!(leaves[2].bytes, bytes[3 * stride..]);
            assert_eq!(leaves.iter().map(|l| l.stack_bytes).collect::<Vec<_>>(), [8, 40, 16]);
            assert!(leaves.iter().all(|l| l.align == 16));
            let start = bytes.as_ptr();
            let single = extract(bytes, t, &[(0, 8)]).unwrap().next().unwrap();
            assert_eq!(single.bytes.as_ptr(), start);
        }
    }

    #[test]
    fn rejects_missing_overlapping_or_misaligned_leaf_boundaries() {
        assert!(target("riscv32").is_err());
        for t in TARGETS {
            let bad = |entries: &[(i64, i64)]| extract(vec![0; 16], t, entries).is_err();
            assert!(bad(&[]));
            assert!(bad(&[(4, 8)]));
            for offset in [-1, 0, 16, i64::MAX] {
                assert!(bad(&[(0, 8), (offset, 8)]));
            }
            assert!(bad(&[(0, 8), (8, 8), (4, 8)]));
            assert!(bad(&[(0, 8), (4, -1)]));
            assert!(extract(Vec::new(), t, &[(0, 8)]).is_err());
            assert_eq!(bad(&[(0, 0)]), t.arch == "x86_64");
            assert_eq!(bad(&[(0, 8), (2, 8)]), t.stride == 4);
            assert_eq!(extract(vec![0; 6], t, &[(0, 8)]).is_err(), t.stride == 4);
        }
    }
}
