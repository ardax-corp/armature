//! Linux stress probe for the embedded provider, excluding Cargo and frontend work.
use compiler::native_mir::{MirBinOp, MirFunc, MirInst, MirTy, NativeBody, Terminator, ValueId};

fn main() -> Result<(), String> {
    // Request the same verified input repeatedly so caller-owned MIR storage
    // stays constant. Every request must produce its own machine code.
    let mut f = MirFunc::new("fold");
    f.types = vec![MirTy::I64; 1024];
    f.params = vec![ValueId(0), ValueId(1)];
    f.ret_ty = Some(MirTy::I64);
    for i in 2..1024 {
        f.blocks[0].insts.push(MirInst::Bin {
            dest: ValueId(i),
            op: if i == 2 { MirBinOp::Add } else { MirBinOp::Xor },
            ty: MirTy::I64,
            lhs: ValueId(i - 1),
            rhs: ValueId(i - 2),
        });
    }
    f.blocks[0].term = Some(Terminator::Return {
        lo: Some(ValueId(1023)), hi: None, more: vec![],
    });
    let body = NativeBody { name: "fold".into(), entry: None, mir: f };
    let now = std::time::Instant::now();
    let leaves = armature_select::compile_package_leaves(&[body], &[0; 128], "x86_64", true)?;
    let elapsed = now.elapsed();
    assert_eq!(leaves.len(), 128);
    let mut size = 0;
    for leaf in leaves {
        let leaf = leaf?;
        assert_eq!(leaf.sites, [ValueId(2)]);
        size += leaf.code.bytes.len();
    }
    println!("128 leaves, {size} code bytes in {elapsed:?}");
    if let Ok(status) = std::fs::read_to_string("/proc/self/status") {
        if let Some(peak) = status.lines().find(|line| line.starts_with("VmHWM:")) {
            println!("{peak}");
        }
    }
    Ok(())
}
