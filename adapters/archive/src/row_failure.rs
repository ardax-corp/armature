//! A borrowed row hook can signal failure without unwinding through a live
//! owner. All failure edges carry that owner and a reason to one cleanup.
use super::{BITCAST, BRANCH, CALL, CONST, FIELD, OWNER, RETURN, TO_BOOL, TRAP,
            Calls, Cmp, MirFunc, OwnedRead, ReadSites, Ty, compare};

impl OwnedRead {
    // Indexed reads already reserve blocks for reading and bounds failure.
    // Each fallible stage adds a success continuation. A length-only read
    // needs both continuations when it becomes fallible.
    pub(super) fn additional_blocks(&self, calls: &Calls) -> i64 {
        let length = i64::from(calls.try_length.is_some());
        if self.at.is_some() { length + i64::from(calls.try_read.is_some()) }
        else { 2 * length }
    }

    pub(super) fn emit_fallible(&self, f: &MirFunc, calls: &Calls, out: &mut Vec<i64>,
        block: i64, owner: i64, n: i64, at: Option<i64>,
    ) -> Result<ReadSites, String> {
        let release = calls.release.ok_or("owner release requires --release")?;
        let length = calls.try_length.or(calls.length).ok_or("owned vector requires --array-len")?;
        let mut sites = ReadSites {
            length: out.len() as i64, release: 0, cleanup: None, extra: [0; 3],
        };
        let fail = block + self.additional_blocks(calls) + 2 * i64::from(at.is_some());
        // All entry paths emit three instructions before branching.
        out.extend([CALL, length, 1, owner]);
        if calls.try_length.is_some() {
            out.extend([CONST, 3, 0, compare(Ty::I64, Cmp::Lt)?, n, n + 1]);
            out.extend([BRANCH, n + 2, fail, 2, owner, n + 1, block + 1]);
            if let Some(i) = at {
                out.extend([3, owner, i, n, 3, OWNER, 3, 3, 2]);
            } else {
                out.extend([2, owner, n, 2, OWNER, 3, 1]);
                sites.release = out.len() as i64;
                out.extend([CALL, release, 1, 0, RETURN, 1]);
            }
        }
        if let Some(i) = at {
            let read = calls.try_read.or(calls.read).ok_or("indexed read requires --array-read")?;
            let (row, index, len, reason) = if calls.try_length.is_some() {
                (0, 1, 2, 3)
            } else {
                (owner, i, n, n + 1)
            };
            let access = fail - 1 - i64::from(calls.try_read.is_some());
            out.extend([CONST, 3, 5, compare(Ty::I64, Cmp::ULt)?, index, len]);
            out.extend([BRANCH, reason + 1, access, 2, row, index, fail, 2, row, reason]);

            let ty = f.ty(self.result);
            let convert = i64::from(ty != Ty::I64);
            let checked = calls.try_read.is_some();
            out.extend([2, OWNER, 3, if checked { 5 } else { 2 + convert }]);
            sites.extra[0] = out.len() as i64;
            out.extend([CALL, read, 2, 0, 1]);
            let value = if checked {
                // {word, status}. Compare all 64 status bits before converting
                // the payload to the source element type.
                out.extend([FIELD, 2, 0, FIELD, 2, 1, CONST, 3, 0, compare(Ty::I64, Cmp::Eq)?, 4, 5]);
                out.extend([BRANCH, 6, fail - 1, 2, 0, 3, fail, 2, 0, 5]);
                out.extend([2, OWNER, 3, 1 + convert]);
                1
            } else { 2 };
            if convert != 0 {
                out.extend([if ty == Ty::Bool { TO_BOOL } else { BITCAST }, value]);
            }
            sites.release = out.len() as i64;
            out.extend([CALL, release, 1, 0, RETURN, value + convert]);
        }

        out.extend([2, OWNER, 3, 2 + i64::from(calls.reporter >= 0)]);
        sites.cleanup = Some(out.len() as i64);
        out.extend([CALL, release, 1, 0, CONST, 3, self.result.0 as i64]);
        if calls.reporter >= 0 {
            sites.extra[1] = out.len() as i64;
            out.extend([CALL, calls.reporter, 2, 1, 3]);
        }
        sites.extra[2] = out.len() as i64;
        out.extend([TRAP, 1, 3]);
        Ok(sites)
    }
}
