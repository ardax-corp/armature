use compiler::native_mir::{MirTy, NativeBody};

// The compiler exports the layout field but keeps its TwoSlot variant
// private. Locate the discriminant through two public layout constructors
// and round-trip a TwoSlot (archive tag 1) without assuming byte offsets.
pub(crate) fn two_slot(mut body: NativeBody) -> NativeBody {
    use compiler::native_mir::archive;
    let encode = |b: &NativeBody| archive::encode(std::slice::from_ref(b), &Default::default(), &[]);
    let mut bytes = encode(&body);
    body.mir.ret_layout = MirTy::NicheOpt.layout();
    let other = encode(&body);
    let mut changed = bytes.iter_mut().zip(other).filter(|(a, b)| **a != *b);
    let (layout, tag) = changed.next().unwrap();
    assert_eq!((*layout, tag), (0, 2));
    *layout = 1;
    assert!(changed.next().is_none());
    archive::decode(&bytes).unwrap().0.pop().unwrap()
}
