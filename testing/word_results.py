"""Format 35 flattened scalar results, including the target C return ABI."""
from pathlib import Path
import platform
import struct
import subprocess
import sys

work = Path(sys.argv[1])
archive = work / "words.ccoil"
driver = "scripts/archive-object.sh"
emitter = "target/armature-emit"
selector = "target/archive-build/debug/armature-select"
roots = "word_mix,shifted,diagonal,amount_if"
signatures = {
    "triple$words": "i64+f64+i64,i64,f64,i64",
    "three_doubles$words": "f64+f64+f64,f64,f64,f64",
    "four_doubles$words": "f64+f64+f64+f64,f64,f64",
    "packet$words": "bool+i64+f64+bool+i64,i64,f64,bool",
}
imports = []
for name, signature in signatures.items():
    imports.extend(["--import", "@" + name, name, signature])


def compile_group(arch, mode, selection, *flags):
    obj = work / f"{arch}-words-{mode}.o"
    subprocess.run([driver, archive, "--closure", selection, arch, obj,
                    "--unwind-tables", "--debug-lines", *flags], check=True)
    return obj


def check_native(objects):
    exe = work / "check-words"
    subprocess.run(["cc", "-O2", "-Wall", "-Wextra", "-Werror", "tests/words.c",
                    *objects, "-o", exe], check=True)
    subprocess.run([exe], check=True)


for arch in ("x86_64", "aarch64", "riscv64", "x86_64-macos", "aarch64-macos", "x86_64-windows"):
    plain = compile_group(arch, "plain", roots)
    opt = compile_group(arch, "opt", roots, "--optimize")
    calls = compile_group(arch, "calls", roots, "--optimize", *imports)
    defs = compile_group(arch, "defs", ",".join(signatures))
    if arch == platform.machine():
        for objects in [[plain], [opt], [calls, defs]]:
            check_native(objects)


def reject(data, name, diagnostic, *args):
    path = work / "bad-words.cnmir"
    path.write_bytes(data)
    run = subprocess.run([emitter, "x86_64", name, path, *args], capture_output=True)
    assert run.returncode and not run.stdout and diagnostic.encode() in run.stderr, run


name = "triple$words"
body = subprocess.check_output([selector, archive, name])
label, = struct.unpack_from("<I", body, body.index(name.encode()) + len(name) + 4)
call = subprocess.check_output([selector, archive, "word_mix"])
binding = ["--import", str(label), name]
for shape in ["i64+f64", "i64+f64+bool", "i64+f64+i64+i64", "i64+i64+f64"]:
    reject(call, "word_mix", "signature mismatch", *binding, shape + ",i64,f64,i64")
reject(call, "word_mix", "conflicting MIR result layouts", *binding, signatures[name],
       "--import", str(label + 1), name, "i64+f64+bool,i64,f64,i64")
# The fixture returns v2, v1, v0. Keep type and value counts independent.
ret = struct.pack("<BBIBIII", 2, 1, 2, 1, 1, 1, 0)
assert body.count(ret) == 1
runtime = ("--coil-unwind", "product_bail")
for flags in ((), runtime):
    reject(body.replace(ret, ret[:-8] + bytes(8)), name, "wrong MIR return word count", *flags)
    reject(body.replace(ret, ret[:-4] + struct.pack("<I", 1)), name, "wrong type", *flags)
# Rewrite the tuple tail in both the signature and the return. Keep the
# two leading words and the single basic block intact.
at = body.index(ret) - 12 - 8
header = struct.pack("<BBIBB", 0, 1, 1, 0, 1)
assert body[at:at + len(header)] == header
layout = body[at:body.index(ret) + len(ret)]


def replace_tail(section, types, values):
    assert section.count(layout) == 1
    signature = struct.pack("<BBI", 0, 1, len(types)) + bytes(types) + bytes([1])
    blocks = layout[len(header):-len(ret)]
    result = ret[:-8] + struct.pack("<I", len(values))
    result += b"".join(struct.pack("<I", value) for value in values)
    return section.replace(layout, signature + blocks + result)


def check_runtime(path, names):
    obj = subprocess.check_output([emitter, "x86_64", names, path, *runtime])
    assert obj.startswith(b"\x7fELF")


# A caller and callee can agree on the first two fields and still disagree
# on the size or type of the tail. The modified definitions are valid alone.
for group in ("word_mix," + name, name + ",word_mix"):
    section = subprocess.check_output([selector, archive, group])
    path = work / "mixed.cnmir"
    path.write_bytes(section)
    check_runtime(path, group)
    reject(replace_tail(section, [], []), group, "signature mismatch", *runtime)
    reject(replace_tail(section, [1], [1]), group, "signature mismatch", *runtime)
    reject(replace_tail(section, [0, 0], [0, 2]), group, "signature mismatch", *runtime)

# The caller must bound the number of extra result IDs before reading them.
# The first call has one such ID immediately before its label and arity.
extra = call.index(struct.pack("<II", label, 3)) - 8
assert call[extra:extra + 4] == struct.pack("<I", 1)
reject(call[:extra] + struct.pack("<I", 15) + call[extra + 4:], "word_mix",
       "MIR call word count", *runtime)

# Reference fields cannot use the scalar result buffer.
reject(replace_tail(body, [3], [0]), name, "unsupported MIR type", *runtime)
# Exercise the exact format limit even when Coil keeps large tuples on the heap.
for n in (16, 17):
    data = replace_tail(body, [0] * (n - 2), [0] * (n - 2))
    if n == 17:
        reject(data, name, "invalid MIR result word count")
        reject(data, name, "invalid MIR result word count", *runtime)
    else:
        path = work / "limit.cnmir"
        path.write_bytes(data)
        check_runtime(path, name)
        obj = work / "limit.o"
        obj.write_bytes(subprocess.check_output([emitter, platform.machine(), name, path]))
        exe = work / "check-limit"
        subprocess.run(["cc", "-O2", "-Wall", "-Wextra", "-Werror", "-DLIMIT",
                        "tests/words.c", obj, "-o", exe], check=True)
        subprocess.run([exe], check=True)
print("Checked standalone and runtime scalar word results, signatures, malformed returns and the 16-word limit")
