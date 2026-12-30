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
reject(body.replace(ret, ret[:-8] + bytes(8)), name, "wrong MIR return word count")
reject(body.replace(ret, ret[:-4] + struct.pack("<I", 1)), name, "wrong type")
# Grow just the scalar result in a test section to exercise the exact
# format limit even when Coil keeps large source tuples on the heap.
at = body.index(ret) - 12 - 8
header = struct.pack("<BBIBB", 0, 1, 1, 0, 1)
assert body[at:at + len(header)] == header
for n in (16, 17):
    expanded = struct.pack("<BBI", 0, 1, n - 2) + bytes(n - 2) + bytes([1])
    data = body[:at] + expanded + body[at + len(header):]
    data = data.replace(ret, ret[:-8] + struct.pack("<I", n - 2) + bytes(4 * (n - 2)))
    if n == 17:
        reject(data, name, "invalid MIR result word count")
    else:
        path = work / "limit.cnmir"
        path.write_bytes(data)
        obj = work / "limit.o"
        obj.write_bytes(subprocess.check_output([emitter, platform.machine(), name, path]))
        exe = work / "check-limit"
        subprocess.run(["cc", "-O2", "-Wall", "-Wextra", "-Werror", "-DLIMIT",
                        "tests/words.c", obj, "-o", exe], check=True)
        subprocess.run([exe], check=True)
print("Checked scalar word results, split signatures, malformed returns and the 16-word limit")
