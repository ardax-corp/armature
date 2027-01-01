use common::{HeapSnapshot, SnapWord, StartupOp, WORD_SCALAR};
use compiler::native_mir::{MirConst, MirFunc, MirInst, MirTy, NativeBody, Terminator, ValueId};

fn freeze(
    selected: &mut [NativeBody], startup: &[StartupOp], pool: &[u64], kinds: &[u8], count: u32,
) -> Result<(), String> {
    super::freeze(selected, startup, pool, kinds, count, None).map(|_| ())
}

fn reader(name: &str, slot: u32, ty: MirTy) -> NativeBody {
    let mut mir = MirFunc::new(name);
    mir.types.push(ty);
    mir.ret_ty = Some(ty);
    mir.blocks[0].insts.push(MirInst::LoadStatic { dest: ValueId(0), slot });
    mir.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(0)), hi: None, more: vec![] });
    NativeBody { name: name.into(), entry: None, mir }
}

fn pool(slot: u32, word: SnapWord) -> Vec<u64> {
    HeapSnapshot { objects: vec![], statics: vec![(slot, word)] }.encode()
}

const RESTORE: StartupOp = StartupOp::Restore { at: 0 };

#[test]
fn scalar_reads_keep_the_original_destination_and_bits() {
    for (bits, expected) in [
        (u64::MAX, MirConst::I64(-1)),
        (1 << 63, MirConst::F64(1 << 63)),
        (0x7ff8_0000_0000_1234, MirConst::F64(0x7ff8_0000_0000_1234)),
        (0x101, MirConst::Bool(true)),
        (0x102, MirConst::Bool(false)),
    ] {
        let mut selected = [reader("first", 1, expected.ty()), reader("second", 1, expected.ty())];
        let mut words = vec![42];
        words.extend(pool(1, SnapWord::Raw(bits)));
        freeze(&mut selected, &[StartupOp::Restore { at: 1 }], &words, &[WORD_SCALAR; 2], 2).unwrap();
        for body in selected {
            assert_eq!(body.mir.blocks[0].insts, [MirInst::Const { dest: ValueId(0), c: expected }]);
        }
    }
}

#[test]
fn require_one_raw_snapshot_for_the_selected_slot() {
    let read = |ops: &[StartupOp], words: &[u64]| {
        freeze(&mut [reader("read", 0, MirTy::I64)], ops, words, &[WORD_SCALAR], 1)
    };
    let words = pool(0, SnapWord::Raw(7));
    assert!(read(&[RESTORE], &words).is_ok());
    assert!(read(&[], &words).is_err());
    assert!(read(&[RESTORE, RESTORE], &words).is_err());
    assert!(read(&[RESTORE], &words[..words.len() - 1]).is_err());
    assert!(read(&[StartupOp::Restore { at: u32::MAX }], &words).is_err());
    let unit = pool(0, SnapWord::UnitEnum { tag: 0, err_bit: false });
    assert!(read(&[RESTORE], &unit).is_err());
    assert!(read(&[RESTORE, StartupOp::Init { slot: 0, entry: 1 }], &words).is_err());
    assert!(read(&[RESTORE, StartupOp::Call { entry: 1 }], &words).is_err());
}

#[test]
fn reject_out_of_range_conflicting_and_written_slots() {
    let words = pool(0, SnapWord::Raw(7));
    let read = || reader("read", 0, MirTy::I64);
    // A matching snapshot and kind cannot legitimize an invalid slot number.
    assert!(freeze(&mut [read()], &[RESTORE], &words, &[WORD_SCALAR], 0).is_err());
    let mut mixed = [read(), reader("other", 0, MirTy::F64)];
    assert!(freeze(&mut mixed, &[RESTORE], &words, &[WORD_SCALAR], 1).is_err());

    let mut writer = reader("write", 0, MirTy::I64);
    writer.mir.types.push(MirTy::Bool);
    writer.mir.blocks[0].insts.push(MirInst::StoreStatic {
        dest: ValueId(1), slot: 0, value: ValueId(0),
    });
    assert!(freeze(&mut [read(), writer], &[RESTORE], &words, &[WORD_SCALAR], 1).is_err());
}

#[test]
fn table_requires_private_raw_words() {
    use common::{SnapObject, WORD_POINTER};
    let root = SnapWord::Ref { index: 0, err_bit: false };
    let array = |words| SnapObject::Array { elem_kind: WORD_SCALAR, words };
    let mut snapshot = HeapSnapshot {
        statics: vec![(1, root)],
        objects: vec![array(vec![SnapWord::Raw(u64::MAX), SnapWord::Raw(1 << 63)])],
    };
    let read = |s: &HeapSnapshot| super::table(s, &super::references(s), root);
    assert_eq!(read(&snapshot).unwrap(), [-1, i64::MIN]);
    let tagged = SnapWord::Ref { index: 0, err_bit: true };
    assert!(super::table(&snapshot, &[1], tagged).is_err());
    snapshot.statics.push((2, tagged));
    assert!(read(&snapshot).is_err());
    snapshot.statics.pop();
    snapshot.objects.push(SnapObject::Array { elem_kind: WORD_POINTER, words: vec![root] });
    assert!(read(&snapshot).is_err());
    snapshot.objects.pop();
    for object in [
        array(vec![]),
        array(vec![SnapWord::UnitEnum { tag: 1, err_bit: false }]),
        SnapObject::Array { elem_kind: WORD_POINTER, words: vec![SnapWord::Raw(0)] },
        SnapObject::Bytes(vec![1, 2]),
    ] {
        snapshot.objects[0] = object;
        assert!(read(&snapshot).is_err());
    }
}
