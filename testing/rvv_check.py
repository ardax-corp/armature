"""Compare complete RVV leaf functions with Clang's integrated assembler."""
from pathlib import Path
from elf_functions import functions
import subprocess


def reference():
    yield ".option norvc"
    for bits in (8, 16, 32, 64):
        n = 128 // bits
        names = ["mix", "mul", "shl", "shru", "shrs", "reverse", "pick"]
        if bits == 32:
            names.append("reuse")
        if bits == 8:
            names.append("broadcast")
        if bits >= 32:
            names.extend(["fadd", "fsub", "fmul", "fdiv", "freverse"])
        for name in names:
            label = f"{name}{bits}"
            yield f".globl {label}\n.type {label},@function\n{label}:"
            yield f"vsetivli zero,{n},e{bits},m1,ta,ma"
            yield f"vle{bits}.v v1,(a1)"
            if name in ("reverse", "freverse", "pick", "broadcast"):
                if name == "broadcast":
                    yield "vrgather.vi v31,v1,15"
                else:
                    if name != "pick" or n == 2:
                        yield "vid.v v30"
                        yield f"vrsub.vi v30,v30,{n-1}"
                    else:
                        yield "vmv.v.i v30,1"
                        for i in range(1, n):
                            yield f"vmv.v.i v31,{(i*i+1) % n}"
                            yield f"vslideup.vi v30,v31,{i}"
                    yield "vrgather.vv v31,v1,v30"
                yield "vmv.v.v v1,v31"
                result = 1
            else:
                yield f"vle{bits}.v v2,(a2)"
                if name == "mix":
                    yield "vadd.vv v3,v1,v2"
                    yield "vsub.vv v4,v1,v2"
                    yield "vand.vv v3,v3,v1"
                    yield "vor.vv v4,v4,v2"
                    yield "vxor.vv v3,v3,v4"
                    result = 3
                elif name == "reuse":
                    # Keep v1 live. Both multiply and subtract can write v2,
                    # but the intervening double needs a separate register.
                    yield "vmul.vv v2,v1,v2"
                    yield "vadd.vv v3,v1,v1"
                    yield "vsub.vv v2,v1,v2"
                    yield "vxor.vv v2,v2,v3"
                    yield "vadd.vv v2,v2,v1"
                    result = 2
                else:
                    opcode = {"shl": "sll", "shru": "srl", "shrs": "sra"}.get(name, name)
                    yield f"v{opcode}.vv v1,v1,v2"
                    result = 1
            yield f"vse{bits}.v v{result},(a0)"
            yield "ret"
            yield f".size {label},.-{label}"


path = Path("target/rvv-reference.o")
subprocess.run(["clang", "--target=riscv64-linux-gnu", "-march=rv64gcv",
                "-x", "assembler", "-c", "-", "-o", path],
               input="\n".join(reference()) + "\n", text=True, check=True)
expected = functions(path)
actual = functions(Path("target/rvv-vector.o"))
assert len(expected) == 40
for name, code in expected.items():
    assert actual[name] == code, (name, code.hex(), actual[name].hex())
for name in ("integer_bytes", "value_bytes", "value_product", "value_stack", "value_reverse", "value_scale",
             "value_self_shift", "value_self_shift8",
             "array_add", "array_update", "array_mix", "dot_pairs", "product_delta", "double_product", "sum_nine", "mul_then_add", "mul_then_add_blocks"):
    assert any(op & 0x7f == 0x57 for op in actual[name][::4]), name
for name, code in functions(Path("target/rvv-base.o")).items():
    assert all(op & 0x7f != 0x57 for op in code[::4]), name
print(len(expected), "RVV functions match Clang, baseline contains no vector arithmetic")


def attributes(path, vector):
    tags = subprocess.check_output(["readelf", "-A", path], text=True)
    assert "Tag_RISCV_stack_align: 16-bytes" in tags, (path, tags)
    line, = [line for line in tags.splitlines() if "Tag_RISCV_arch:" in line]
    arch = line.split('"')[1].split("_")
    assert arch[:4] == ["rv64i2p1", "m2p0", "f2p2", "d2p2"], (path, arch)
    assert ("v1p0" in arch) == vector, (path, arch)
    assert ("zvl128b1p0" in arch) == vector, (path, arch)


attributes("target/rvv-base.o", False)
attributes("target/rvv-vector.o", True)
attributes("target/rvv-check", True)
print("RV64 profile attributes verified before and after linking")
