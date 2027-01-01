"""Test-only slicing of the known, locally compiled Coil fixtures.

Only the driver knows body boundaries in general. These fixtures put their
non-inlined scalar functions next to one another immediately before main.
Keep inline scopes intact and rebuild the body count for each test.
"""
from pathlib import Path
from elf_functions import functions as elf_functions
from mixed_dot_checks import mixed_dot_checks
import os
import re
import struct
import subprocess


def fixture_bodies(fixture, suffix=""):
    archive = Path(f"target/{fixture}{suffix}.ccoil").read_bytes()
    assert archive.count(b"CNMIR") == 1
    data = archive[archive.index(b"CNMIR"):]
    assert data[5] == 35, f"review new Coil native MIR version {data[5]}"
    offset = 10
    for _ in range(struct.unpack_from("<I", data, 6)[0]):
        offset += 4 + struct.unpack_from("<I", data, offset)[0] + 17
    header = data[:offset]
    source = Path(f"adapters/fixtures/{fixture}.coil").read_text()
    names = re.findall(r"^fn (\w+)\(", source, re.M)
    if fixture in ("carried", "factory"):
        for parent in (names[1:-1] if fixture == "carried" else names[:2]):
            name, = set(re.findall(rb"(?<![a-zA-Z_])" + re.escape(parent.encode()) + rb"::<lambda@[0-9]+>", data))
            names.insert(names.index(parent) + 1, name.decode())
    if fixture in ("captures", "iteration"):
        # Lambda names contain a byte offset that changes with source formatting.
        parent = names[-2].encode()
        name, = set(re.findall(re.escape(parent) + rb"::<lambda@[0-9]+>", data))
        names.insert(-1, name.decode())
    if fixture == "factory":
        for parent, count in (("pick_op", 2), ("joined", 2), ("nested", 3)):
            targets = dict.fromkeys(re.findall(parent.encode() + rb"::<lambda@[0-9]+>", data))
            assert len(targets) == count
            start = names.index(parent) + 1
            names[start:start] = [name.decode() for name in targets]
    if fixture == "two_captures":
        targets = dict.fromkeys(re.findall(rb"two::<lambda@[0-9]+>", data))
        assert len(targets) == 2
        names[-1:-1] = [name.decode() for name in targets]
    assert names[-1] == "main"
    starts = []
    for name in names:
        key = re.escape(struct.pack("<I", len(name)) + name.encode())
        match, = re.finditer(key + b".{8}" + key, data, re.S)
        starts.append(match.start())
    bodies = {}
    for name, start, end in zip(names, starts, starts[1:]):
        assert start < end, name
        bodies[name] = data[start:end]
    return header, bodies


def sections(fixture):
    header, bodies = fixture_bodies(fixture)
    for name, body in bodies.items():
        yield name, header + struct.pack("<I", 1) + body


def reject(data, message, name="sum", *options):
    path = Path("target/rejected.cnmir")
    path.write_bytes(data)
    run = subprocess.run(["target/test-section", "x86_64", name, path, *options], capture_output=True)
    assert run.returncode and not run.stdout and message.encode() in run.stderr, run


def negative_cases():
    data = Path("target/sum.cnmir").read_bytes()
    reject(data[:5] + b"\x24" + data[6:], "format 35")
    reject(data[:6] + b"\xff" * 4, "truncated")
    reject(data[:-1], "truncated")
    reject(data + b"\x00", "trailing")
    reject(data, "wrong MIR function name", "bad")
    add = bytes([3, 0, 0]) + struct.pack("<III", 2, 0, 1)
    assert data.count(add) == 1
    reject(data.replace(add, b"\xff" + add[1:]), "unsupported MIR instruction")
    reject(data.replace(add, add[:-4] + b"\xff" * 4), "invalid MIR value index")
    reject(data.replace(add, bytes([3, 0, 1]) + add[3:]), "wrong type")


def recursion():
    (name, data), = sections("recursion")
    path = Path(f"target/{name}.cnmir")
    path.write_bytes(data)
    start = data.index(struct.pack("<I", len(name)) + name.encode()) + 4 + len(name)
    body, label = struct.unpack_from("<II", data, start)
    assert body != label
    wrong = data[:start + 4] + struct.pack("<I", body) + data[start + 8:]
    reject(wrong, "unbound MIR call target", name)
    for arch in ("x86_64", "aarch64", "riscv64"):
        obj = Path(f"target/{arch}-{name}.o")
        obj.write_bytes(subprocess.check_output(["target/test-section", arch, name, path]))
        relocations = subprocess.check_output(["readelf", "-rW", obj], text=True)
        assert relocations.count(name) == 2, relocations
    print("Recursive calls use the MIR entry label on all three targets")


def pair_results():
    header, bodies = fixture_bodies("pairs")
    providers = ["choice", "reading", "integers", "doubles", "values", "chosen", "read_or",
                 "swap_flags", "maybe_flag", "flag_or", "mark_word", "flagged_number"]
    consumers = ["distance", "difference", "combine_pair", "reversed", "check_flags", "number_flag"]
    def section(names):
        return header + struct.pack("<I", len(names)) + b"".join(bodies[n] for n in names)
    def label(name):
        return struct.unpack_from("<I", bodies[name], 8 + len(name))[0]
    imports = []
    for name, result, args in [("integers", "i64+i64", "i64,i64"),
                               ("doubles", "f64+f64", "f64,f64"),
                               ("values", "i64+f64", "i64,f64"),
                               ("swap_flags", "bool+bool", "bool,bool"),
                               ("flagged_number", "bool+f64", "f64,bool")]:
        imports.extend(["--import", str(label(name)), name, result + "," + args])
    for suffix, names, flags in [
        ("pairs", consumers + providers, []),
        ("pairs-opt", providers + consumers, ["--optimize"]),
        ("pairs-providers", providers, []),
        ("pairs-consumers", consumers, imports + ["--optimize"]),
    ]:
        path = Path(f"target/{suffix}.cnmir")
        path.write_bytes(section(names))
        if suffix == "pairs-opt":
            path.with_suffix(".names").write_text(",".join(names) + "\n")
        for arch in ("x86_64", "aarch64", "riscv64"):
            obj = Path(f"target/{arch}-{suffix}.o")
            obj.write_bytes(subprocess.check_output(
                ["target/test-section", arch, ",".join(names), path, *flags]))
    data = section(["combine_pair"])
    reject(data, "signature mismatch", "combine_pair", "--import", str(label("values")),
           "values", "f64+i64,i64,f64")
    call = struct.pack("<BIBIII", 8, 2, 1, 3, 0, label("values"))
    assert data.count(call) == 1
    reject(data.replace(call, struct.pack("<BIBIII", 8, 2, 1, 2, 0, label("values"))),
           "duplicate definition", "combine_pair", *imports)
    data = section(["values"])
    ret = struct.pack("<BBIBII", 2, 1, 0, 1, 1, 0)
    assert data.count(ret) == 1
    reject(data.replace(ret, struct.pack("<BBIBII", 2, 1, 0, 1, 0, 0)),
           "wrong type", "values")
    tags = section(["chosen", "choice"])
    release = struct.pack("<BIIB", 53, 8, 4, 0)
    assert tags.count(release) == 1
    reject(tags.replace(release, struct.pack("<BIIB", 53, 8, 3, 0)),
           "unsupported MIR tag release", "chosen,choice")
    one = struct.pack("<BQI", 0, 1, 3)
    assert tags.count(one) == 1
    reject(tags.replace(one, struct.pack("<BQI", 0, 8, 3)),
           "unproven MIR option tag", "chosen,choice")
    for mode in [("--coil-rc",), ("--coil-unwind", "panic", "--defer", "queue")]:
        reject(tags.replace(release, struct.pack("<BIIB", 53, 8, 3, 0)),
               "unsupported MIR tag release", "chosen,choice", *mode)
        reject(tags.replace(one, struct.pack("<BQI", 0, 8, 3)),
               "unproven MIR option tag", "chosen,choice", *mode)
    reject(section(["chosen"]), "unproven MIR option tag", "chosen",
           "--import", str(label("choice")), "choice", "i64+i64,i64,bool")
    reject(section(["check_flags"]), "signature mismatch", "check_flags",
           "--import", str(label("swap_flags")), "swap_flags", "i64+i64,bool,bool")
    reject(section(["number_flag"]), "signature mismatch", "number_flag",
           "--import", str(label("flagged_number")), "flagged_number", "i64+f64,f64,bool")
    reject(section(["flag_or"]), "unproven MIR option tag", "flag_or",
           "--import", str(label("maybe_flag")), "maybe_flag", "bool+i64,bool,bool")
    # Redirect a Bool/Bool call to Bool/I64 with identical ABI carriers.
    def flag_call(name):
        return struct.pack("<BIBIII", 8, 2, 1, 3, 0, label(name))
    for names in [["check_flags", "maybe_flag"], ["maybe_flag", "check_flags"]]:
        data = section(names)
        assert data.count(flag_call("swap_flags")) == 1
        reject(data.replace(flag_call("swap_flags"), flag_call("maybe_flag")),
               "signature mismatch", ",".join(names))
    print("Two-word scalar returns, tag checks and split imports checked")


def group():
    header, bodies = fixture_bodies("group")
    names = ["weighted_pick", "weighted_total", "bump_base"]
    labels = [4 + len(n) + 4 for n in names]
    data = header + struct.pack("<I", len(names))
    path = Path("target/group.cnmir")
    key = ",".join(names)
    path.write_bytes(data + b"".join(bodies[n] for n in names))
    for arch in ("x86_64", "aarch64", "riscv64"):
        obj = Path(f"target/{arch}-group.o")
        obj.write_bytes(subprocess.check_output(["target/test-section", arch, key, path]))
        relocations = subprocess.check_output(["readelf", "-rW", obj], text=True)
        for callee in ("weighted_pick", "bump_base"):
            assert relocations.count(callee) == 1, relocations
    reject(path.read_bytes(), "wrong MIR body count", "weighted_pick")
    a, caller, b = [bytearray(bodies[n]) for n in names]
    left, right = labels[0], labels[2]
    first = a[left:left+4]
    a[left:left+4] = b[right:right+4]
    reject(data + a + caller + b, "duplicate MIR entry label", key)
    b[right:right+4] = first
    reject(data + a + caller + b, "call signature mismatch", key)
    print("Forward and backward MIR calls resolve with checked scalar signatures")


def bindings():
    header, bodies = fixture_bodies("group")

    def label(name):
        return str(struct.unpack_from("<I", bodies[name], 8 + len(name))[0])

    caller = "weighted_total"
    path = Path("target/caller.cnmir")
    path.write_bytes(header + struct.pack("<I", 1) + bodies[caller])
    provider = Path("target/provider.cnmir")
    provider.write_bytes(header + struct.pack("<I", 1) + bodies["bump_base"])
    base = ["--import", label("bump_base"), "bump_base", "i64"]
    pick = ["--import", label("weighted_pick"), "select_amount", "f64,bool,f64,i64"]
    Path("target/caller.args").write_text(" ".join(base + pick) + "\n")

    for arch in ("x86_64", "aarch64", "riscv64"):
        driver = ["target/test-section", arch]
        obj = Path(f"target/{arch}-caller.o")
        run = subprocess.run(driver + [caller, path, *base, "--sites", *pick],
                             capture_output=True, check=True)
        assert run.stderr.split()[:3] == [b"0", b"0", b"3"]
        obj.write_bytes(run.stdout)
        Path(f"target/{arch}-provider.o").write_bytes(
            subprocess.check_output(driver + ["bump_base", provider]))
        symbols = subprocess.check_output(["readelf", "-Ws", obj], text=True)
        assert sorted(row.split()[-1] for row in symbols.splitlines()
                      if " UND " in row and "GLOBAL" in row) == ["bump_base", "select_amount"]

    for options, message in [
            (base, "unbound MIR call target"),
            (base + pick[:-1] + ["f64,i64,f64,i64"], "call signature mismatch"),
            (base + pick[:-1] + ["i64,bool,f64,i64"], "call signature mismatch"),
            (base + pick[:-1] + ["f64,bool,f64"], "call signature mismatch"),
            (base + base, "duplicate MIR entry label"),
            (["--import", label(caller), "other", "i64"], "duplicate MIR entry label"),
            (base + pick[:2] + [caller, pick[3]], "duplicate MIR function"),
            (["bump_base", *base], "invalid MIR import symbol"),
            (base + pick[:2] + ["bump_base", pick[3]], "conflicting MIR import"),
            (["--import", "4294967295", "other", "i64"], "invalid MIR import label")]:
        run = subprocess.run(["target/test-section", "x86_64", caller, path, *options],
                             capture_output=True)
        assert run.returncode and not run.stdout and message.encode() in run.stderr, run
    print("Typed cross-object and C imports resolve, conflicting bindings rejected")


def hosts():
    header, bodies = fixture_bodies("clock_calls")
    path = Path("target/clocks.cnmir")
    path.write_bytes(header + struct.pack("<I", len(bodies)) + b"".join(bodies.values()))
    names = ",".join(bodies)
    wall = ["--host", "121", "test_wall", "i64", "--host", "123", "test_sleep", "i64,i64"]
    mono = ["--host", "122", "test_mono", "i64"]
    for arch in ("x86_64", "aarch64", "riscv64"):
        obj = Path(f"target/{arch}-clocks.o")
        # A regular entry label with the same number is independent.
        obj.write_bytes(subprocess.check_output(
            ["target/test-section", arch, names, path, *wall, *mono,
             "--import", "122", "unrelated", "bool"]))
        relocs = subprocess.check_output(["readelf", "-rW", obj], text=True)
        assert relocs.count("test_mono") == 5 and relocs.count("test_wall") == 1
        assert relocs.count("test_sleep") == 1
        assert "unrelated" not in relocs

    for options, message in [
            (wall, "unsupported MIR host 122"),
            (wall + mono[:-1] + ["f64"], "call signature mismatch"),
            (wall + mono[:-1] + ["i64,bool"], "call signature mismatch"),
            (mono + mono, "duplicate MIR host binding"),
            (["--host", "261", "override", "f64,f64"], "invalid MIR host binding"),
            (["--host", "65536", "too_high", "i64"], "invalid MIR host binding")]:
        run = subprocess.run(["target/test-section", "x86_64", names, path, *options],
                             capture_output=True)
        assert run.returncode and not run.stdout and message.encode() in run.stderr, run
    print("Explicit scalar host bindings and label isolation passed")


def numeric():
    header, bodies = fixture_bodies("numeric")
    data = header + struct.pack("<I", len(bodies)) + b"".join(bodies.values())
    path = Path("target/numeric.cnmir")
    path.write_bytes(data)
    names = ",".join(bodies)
    for arch in ("x86_64", "aarch64", "riscv64"):
        obj = Path(f"target/{arch}-numeric.o")
        obj.write_bytes(subprocess.check_output(
            ["target/test-section", arch, names, path, "numeric_trap"]))
        relocations = subprocess.check_output(["readelf", "-rW", obj], text=True)
        assert relocations.count("numeric_trap") == 1, relocations
    # Same fixture through both readers. Include the trap relocation and
    # exercise both pipelines on every built-in object target.
    for name, body in bodies.items():
        one = Path(f"target/{name}.cnmir")
        one.write_bytes(header + struct.pack("<I", 1) + body)
        for arch in ("x86_64", "aarch64", "riscv64", "riscv64+v",
                     "x86_64-macos", "aarch64-macos", "x86_64-windows"):
            for flags in ([], ["--optimize"]):
                section = subprocess.check_output(
                    ["target/test-section", arch, name, one, "numeric_trap", *flags])
                text = subprocess.check_output(
                    ["target/test-import", arch, name, f"target/{name}.mir", "numeric_trap", *flags])
                assert section == text, (name, arch, flags)
    # tag, destination, no high result, native ID, plain layout, arity, argument
    sqrt = struct.pack("<BIBIBII", 28, 1, 0, 261, 0, 1, 0)
    assert data.count(sqrt) == 1
    for host, arity, diagnostic in [(65535, 1, "unsupported MIR host"),
                                    (261, 2, "invalid numeric MIR signature"),
                                    (265, 1, "invalid numeric MIR signature")]:
        bad = struct.pack("<BIBIBII", 28, 1, 0, host, 0, arity, 0)
        reject(data.replace(sqrt, bad), diagnostic, names)
    for name, host in (("encode_single", 230), ("decode_single", 231)):
        body = Path(f"target/{name}.cnmir").read_bytes()
        call = struct.pack("<BIBIBII", 28, 1, 0, host, 0, 1, 0)
        assert body.count(call) == 1
        opposite = 231 if host == 230 else 230
        for other, arity in ((opposite, 1), (host, 2)):
            bad = struct.pack("<BIBIBII", 28, 1, 0, other, 0, arity, 0)
            reject(body.replace(call, bad), "invalid numeric MIR signature", name)
        reject(body, "invalid MIR host binding", name, "--host", str(host), "shim", "i64,i64")
        for arch in ("x86_64", "aarch64", "riscv64"):
            assert not subprocess.check_output(["nm", "-u", f"target/{arch}-{name}.o"])
    print("Numeric host signatures and checked arithmetic relocations passed")


def locations():
    header, bodies = fixture_bodies("integer")
    names = ["sum", "divide", "power", "series", "left_shift"]
    data = header + struct.pack("<I", len(names)) + b"".join(bodies[n] for n in names)
    path = Path("target/sites.cnmir")
    path.write_bytes(data)
    source = Path("adapters/fixtures/integer.coil").read_bytes()
    expected = [(0, b"x + y"), (1, b"x / y"), (2, b"x ** n"), (3, b"acc * 3"),
                (3, b"acc * 3 + i"), (3, b"i + 1"), (4, b"x << y")]
    for arch in ("x86_64", "aarch64", "riscv64"):
        run = subprocess.run(["target/test-section", arch, ",".join(names), path,
                              "observe", "--sites"], capture_output=True, check=True)
        optimized = subprocess.run(["target/test-section", arch, ",".join(names), path,
                                    "observe", "--sites", "--optimize"], capture_output=True, check=True)
        assert optimized.stderr == run.stderr, arch
        Path(f"target/{arch}-sites.o").write_bytes(optimized.stdout)
        rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
        assert len(rows) == len(expected), rows
        for index, (site, body, value, file_id, start, end, scope) in enumerate(rows):
            assert site == index and scope == 0 and file_id != 0xffffffff
            assert (body, source[start:end]) == expected[index], rows
        assert [row[2] for row in rows[:3]] == [2, 2, 2]
    # Replace the two location tables of a simple sum. Both the source
    # value and its operation have records, but only the latter is inlined.
    single = header + struct.pack("<I", 1) + bodies["sum"]
    ret = struct.pack("<BBIBI", 2, 1, 2, 0, 0)
    offset = single.index(ret, len(header)) + len(ret)
    end = offset
    for stride in (16, 8, 16, 8):
        end += 4 + stride * struct.unpack_from("<I", single, end)[0]
    value = struct.pack("<6I", 1, 2, 5, 6, 9, 0)
    op = struct.pack("<8I", 1, 2, 8, 10, 12, 1, 2, 1)
    for tables, expected_row in [(value + op, [8, 10, 12, 1]),
                                 (bytes(16), [0xffffffff, 0, 0, 0])]:
        test = Path("target/debug.cnmir")
        test.write_bytes(single[:offset] + tables + single[end:])
        run = subprocess.run(["target/test-section", "x86_64", "sum", test,
                              "observe", "--sites"], capture_output=True, check=True)
        assert list(map(int, run.stderr.split())) == [0, 0, 2] + expected_row
    # Wrapping operations have no failure sites, even though their raw IR
    # also represents ordinary checked arithmetic.
    run = subprocess.run(["target/test-section", "x86_64",
                          "wrap_mix,fits_product,guarded_wrap,square_root",
                          "target/numeric.cnmir", "observe", "--sites"],
                         capture_output=True, check=True)
    row, = run.stderr.splitlines()
    assert list(map(int, row.split()[:3])) == [0, 2, 3]
    print("Trap sites match Coil expression spans across bodies and inline scopes")


def callbacks():
    header, bodies = fixture_bodies("callbacks")
    names = ",".join(bodies)
    data = header + struct.pack("<I", len(bodies)) + b"".join(bodies.values())
    path = Path("target/callbacks.cnmir")
    path.write_bytes(data)
    word = ["--callback", "compose_word", "0", "apply_word", "i64,i64,i64"]
    options = word + ["--callback", "choose_amount", "1", "test_word", "bool,i64,i64",
                      "--callback", "choose_amount", "2", "apply_amount", "f64,i64,f64,i64"]
    for arch in ("x86_64", "aarch64", "riscv64"):
        obj = Path(f"target/{arch}-dispatch.o")
        obj.write_bytes(subprocess.check_output(["target/test-section", arch, names, path, *options]))
        relocs = subprocess.check_output(["readelf", "-rW", obj], text=True)
        for symbol, count in (("apply_word", 2), ("test_word", 1), ("apply_amount", 1)):
            assert relocs.count(symbol) == count, relocs
    single = header + struct.pack("<I", 1) + bodies["compose_word"]
    name = "compose_word"
    reject(single, "unbound MIR heap parameter", name)
    reject(single, "duplicate MIR callback", name, *word, *word)
    reject(single, "unused MIR callback", name, *options)
    reject(single, "leading i64 handle", name, *word[:-1], "i64,f64,i64")
    reject(single, "signature mismatch", name, *word[:-1], "bool,i64,i64")
    reject(single, "wrong type", name, *word[:-1], "i64,i64,f64")
    call = struct.pack("<B5I", 30, 2, 0, 1, 1, 0)
    assert single.count(call) == 1
    for target, arg, dicts, reason in [(1, 1, 0, "unbound MIR callback"),
                                       (0, 0, 0, "unsupported MIR type"),
                                       (0, 1, 1, "dictionaries unsupported")]:
        wrong = struct.pack("<B5I", 30, 2, target, 1, arg, dicts)
        reject(single.replace(call, wrong), reason, name, *word)
    # Parameter zero was a callback in the previous body, but is a plain
    # integer in choose_amount. Reusing the prior map would accept this call.
    pred = struct.pack("<B5I", 30, 4, 1, 1, 0, 0)
    assert data.count(pred) == 1
    bad = struct.pack("<B5I", 30, 4, 0, 1, 0, 0)
    reject(data.replace(pred, bad), "unbound MIR callback", names, *options)
    # Direct calls encode every handle as an ordinary word after lowering.
    # Check provenance before that representation can hide an invalid edge.
    def label(function):
        return struct.unpack_from("<I", bodies[function], 8 + len(function))[0]

    def direct(dest, function, *args):
        return struct.pack("<BIBIII", 8, dest, 0, 0, label(function), len(args)) + struct.pack(
            f"<{len(args)}I", *args)

    forward = direct(2, "compose_word", 1, 0)
    assert data.count(forward) == 1
    for wrong, reason in [
        (direct(2, "compose_word", 0, 1), "invalid MIR callback destination"),
        (direct(2, "compose_word", 0, 0), "wrong number of MIR callback arguments"),
        (direct(2, "chain_word", 1, 0), "unbound MIR heap parameter"),
    ]:
        reject(data.replace(forward, wrong), reason, names, *options)
    mixed = direct(4, "choose_amount", 1, 2, 0, 3)
    assert data.count(mixed) == 1
    conflict = direct(4, "choose_amount", 1, 2, 2, 3)
    reject(data.replace(mixed, conflict), "conflicting MIR callback dispatchers", names, *options)
    external = header + struct.pack("<I", 1) + bodies["relay_word"]
    reject(external, "wrong number of MIR callback arguments", "relay_word",
           *word, "--import", str(label("compose_word")), "outside", "i64,i64,i64")
    # Split across both an invoking parameter and a forwarding-only one.
    relay = ["--callback", "relay_word", "1", "apply_word", "i64,i64,i64"]
    shared = relay + options[len(word):]
    imports = ["--import", str(label("relay_word")), "relay_word", "i64,i64,i64",
               "--import", str(label("choose_amount")), "choose_amount", "f64,i64,i64,i64,f64"]
    consumers = ["chain_word", "relay_amount"]
    providers = [key for key in bodies if key not in consumers]
    for part, keys, args in [("consumer", consumers, imports + shared),
                              ("provider", providers, word + shared)]:
        path = Path(f"target/dispatch-{part}.cnmir")
        path.write_bytes(header + struct.pack("<I", len(keys)) + b"".join(bodies[k] for k in keys))
        for arch in ("x86_64", "aarch64", "riscv64"):
            obj = Path(f"target/{arch}-dispatch-{part}.o")
            obj.write_bytes(subprocess.check_output(
                ["target/test-section", arch, ",".join(keys), path, *args]))
            if part == "consumer":
                undefined = subprocess.check_output(["nm", "-u", obj], text=True)
                assert {line.split()[-1] for line in undefined.splitlines()} == {
                    "relay_word", "choose_amount"}, undefined

    chain = header + struct.pack("<I", 1) + bodies["chain_word"]
    target = imports[:4]
    reject(chain, "invalid MIR callback destination", "chain_word", *target,
           "--callback", "relay_word", "0", "apply_word", "i64,i64,i64")
    reject(chain, "must occupy an i64 parameter", "chain_word", *target[:-1], "i64,i64,f64", *relay)
    reject(chain, "aliases host", "chain_word", *target, *relay,
           "--host", "121", "relay_word", "i64,i64,i64")
    reject(chain, "aliases dispatcher", "chain_word", *target, *relay[:3], "relay_word", relay[4])
    reject(data, "conflicting MIR callback dispatchers", names, *options,
           *relay[:3], "another_dispatcher", relay[4])
    reject(single, "unused MIR callback binding", name, *word, *target, *relay)
    print("Callback dispatch and checked forwarding across definitions and imports passed")


def choices():
    header, bodies = fixture_bodies("choices")
    names = ["decrease", "pick_word", "pick_loop", "named_choice"]
    data = header + struct.pack("<I", len(names)) + b"".join(bodies[k] for k in names)
    opts = []
    def label(name):
        return struct.unpack_from("<I", bodies[name], 8 + len(name))[0]
    # The other module already defines bump. Exercise both an imported
    # target and a definition in this group.
    opts.extend(["--import", str(label("bump")), "bump", "i64,i64"])
    for name, handle in [("bump", "11"), ("decrease", "22")]:
        opts.extend(["--function", str(label(name)), handle, "invoke_choice", "i64,i64,i64"])
    for name in names[1:3]:
        for index in ("1", "2"):
            opts.extend(["--callback", name, index, "invoke_choice", "i64,i64,i64"])
    # The toolkit currently emits a diamond and phi. Exercise the equivalent
    # format-35 select in its merge block with the same dominating condition.
    phi = struct.pack("<BB6I", 7, 3, 6, 2, 1, 1, 2, 2)
    select = struct.pack("<BB4I", 70, 3, 6, 0, 1, 2)
    assert data.count(phi) == 1
    key = ",".join(names)
    for mode, payload in [("group", data), ("split", data.replace(phi, select))]:
        path = Path(f"target/choices-{mode}.cnmir")
        path.write_bytes(payload)
        for arch in ("x86_64", "aarch64", "riscv64"):
            obj = Path(f"target/{arch}-choices-{mode}.o")
            obj.write_bytes(subprocess.check_output(["target/test-section", arch, key, path, *opts]))
            relocs = subprocess.check_output(["readelf", "-rW", obj], text=True)
            assert relocs.count("invoke_choice") == 2, relocs
    reject(data, "unbound MIR heap parameter", key, *opts[:14], *opts[19:])
    reject(data, "unbound MIR function", key, *opts[:4], *opts[9:])
    reject(data, "missing or incompatible MIR function target", key, *opts[4:])
    reject(data, "invalid or duplicate MIR function label", key, *opts, *opts[4:9])
    reject(data, "duplicate MIR function handle", key, *opts[:11], "11", *opts[12:])
    reject(data, "missing or incompatible MIR function target", key, *opts[:3], "i64,bool", *opts[4:])
    alloc = struct.pack("<BIB5I", 16, 3, 4, label("bump"), 65536, 0, 0, 0)
    assert data.count(alloc) == 1
    for offset, error in [(10, "arity"), (14, "captured"), (18, "captured"), (22, "captured")]:
        bad = bytearray(alloc)
        bad[offset] = 1
        reject(data.replace(alloc, bad), error, key, *opts)
    home = struct.pack("<BIII", 34, 10, 0, 9)
    assert data.count(home) == 1
    reject(data.replace(home, struct.pack("<BIII", 34, 10, 0, 0)),
           "unsupported MIR callback home", key, *opts)
    ret = struct.pack("<BBIBI", 2, 1, 7, 0, 0)
    assert ret in bodies["named_choice"]
    reject(data.replace(bodies["named_choice"], bodies["named_choice"].replace(
        ret, struct.pack("<BBIBI", 2, 1, 9, 0, 0))), "callback home word escaped", key, *opts)
    reject(data, "unbound MIR heap parameter", key, *opts[:-5])
    wrong = opts.copy()
    wrong[-2] = "different_choice"
    reject(data, "conflicting MIR callback dispatchers", key, *wrong)
    resume = struct.pack("<BIBIBI", 28, 0, 0, 152, 0, 0)
    assert data.count(resume) == 1
    reject(data.replace(resume, struct.pack("<BIBIBI", 28, 0, 0, 150, 0, 0)),
           "unexpected MIR cleanup word", key, *opts)
    wrong = ["i64,i64,f64" if s == "i64,i64,i64" else s for s in opts]
    reject(data, "incompatible MIR function target", key, *wrong)
    # With matching target signatures, reject a mismatch at the merged call itself.
    plain = header + struct.pack("<I", 2) + bodies["pick_word"] + bodies["pick_loop"]
    reject(plain, "signature mismatch", "pick_word,pick_loop", *wrong[14:])
    clear = struct.pack("<BII", 20, 18, 27)
    assert data.count(clear) == 1
    reject(data.replace(clear, struct.pack("<BII", 20, 18, 0)),
           "unsupported MIR clearword", key, *opts)
    for operation in (phi, select):
        bad = operation[:-4] + struct.pack("<I", 3)
        reject(data.replace(phi, bad), "expected MIR callback handle", key, *opts)
    print("Callback choices, named functions, cleanup and incompatible origins checked")


def captures():
    header, bodies = fixture_bodies("captures")
    key = ",".join(bodies)
    data = header + struct.pack("<I", len(bodies)) + b"".join(bodies.values())
    target = list(bodies)[-1]
    label, = struct.unpack_from("<I", bodies[target], 8 + len(target))
    opts = ["--callback", "apply_twice", "0", "invoke_capture", "i64,i64,i64",
            "--capture", str(label), "invoke_capture", "i64,i64,i64"]
    path = Path("target/captures.cnmir")
    path.write_bytes(data)
    for arch in ("x86_64", "aarch64", "riscv64"):
        obj = Path(f"target/{arch}-captures.o")
        obj.write_bytes(subprocess.check_output(["target/test-section", arch, key, path, *opts]))
        assert not subprocess.check_output(["nm", "-u", obj])
        relocs = subprocess.check_output(["readelf", "-rW", obj], text=True)
        assert relocs.count("invoke_capture") == 2 and target in relocs, relocs
    reject(data, "unbound MIR heap parameter", key, *opts[5:])
    reject(data, "duplicate MIR capture binding", key, *opts, *opts[5:])
    reject(data, "mixes handles and captures", key, *opts,
           "--function", "100", "3", "invoke_capture", "i64,i64,i64")
    reject(data, "aliases import", key, *opts,
           "--import", "100", "invoke_capture", "i64,i64,i64")
    reject(data, "aliases host", key, *opts,
           "--host", "100", "invoke_capture", "i64,i64,i64")
    reject(data, "conflicting MIR callback dispatchers", key,
           *opts[:3], "other", *opts[4:])
    alloc = struct.pack("<BIB8I", 16, 4, 4, label, 65539, 0, 3, 0, 1, 2, 21)
    assert data.count(alloc) == 1
    for offset, value, message in [(10, 65538, "partial"), (14, 1, "partial"),
                                   (18, 2, "partial"), (26, 0, "incompatible"),
                                   (30, 4, "unsupported MIR type"), (34, 20, "capture kinds")]:
        bad = bytearray(alloc)
        struct.pack_into("<I", bad, offset, value)
        reject(data.replace(alloc, bad), message, key, *opts)
    # Move the allocation to a successor, or loop back to its block.
    entry = struct.pack("<III", 1, 0, 8) + alloc
    assert data.count(entry) == 1
    later = struct.pack("<IIIBIII", 2, 0, 0, 0, 1, 1, 8) + alloc
    path = Path("target/later.cnmir")
    path.write_bytes(data.replace(entry, later))
    assert subprocess.check_output(["target/test-section", "x86_64", key, path, *opts])
    ret = struct.pack("<BBIBI", 2, 1, 6, 0, 0)
    assert ret in bodies["captured"]
    for term, error in [(struct.pack("<BI", 0, 0), "entry re-entry"),
                        (struct.pack("<BBIBI", 2, 1, 4, 0, 0), "unsupported MIR type")]:
        changed = bodies["captured"].replace(ret, term)
        reject(data.replace(bodies["captured"], changed), error, key, *opts)
    print("Stack captures, generated dispatcher and invalid closure layouts checked")


def shared_dispatch():
    header, bodies = fixture_bodies("two_captures")
    key = ",".join(bodies)
    data = header + struct.pack("<I", len(bodies)) + b"".join(bodies.values())
    path = Path("target/two.cnmir")
    path.write_bytes(data)
    opts = ["--callback", "apply", "0", "invoke_two", "i64,i64,i64"]
    for name in list(bodies)[2:]:
        label, = struct.unpack_from("<I", bodies[name], 8 + len(name))
        opts.extend(["--capture", str(label), "invoke_two", "i64,i64,i64"])
    for arch in ("x86_64", "aarch64", "riscv64"):
        obj = Path(f"target/{arch}-two.o")
        obj.write_bytes(subprocess.check_output(["target/test-section", arch, key, path, *opts]))
        assert not subprocess.check_output(["nm", "-u", obj])
        symbols = subprocess.check_output(["readelf", "-Ws", obj], text=True)
        assert symbols.count("invoke_two") == 1
    reject(data, "conflicting MIR import signatures", key, *opts[:-1], "i64,i64,bool")
    reject(data, "unbound MIR function", key, *opts[:-4])
    print("Shared dispatcher with distinct closure layouts checked")


def iteration():
    for fixture in ("iteration", "carried"):
        header, bodies = fixture_bodies(fixture)
        key = ",".join(bodies)
        data = header + struct.pack("<I", len(bodies)) + b"".join(bodies.values())
        dispatch = "invoke_old" if fixture == "carried" else "invoke_i"
        opts = ["--callback", next(iter(bodies)), "0", dispatch, "i64,i64,i64"]
        for target, body in bodies.items():
            if "::<lambda@" in target:
                label, = struct.unpack_from("<I", body, 8 + len(target))
                opts.extend(["--capture", str(label), dispatch, "i64,i64,i64"])
        path = Path(f"target/{fixture}.cnmir")
        path.write_bytes(data)
        for arch in ("x86_64", "aarch64", "riscv64"):
            obj = Path(f"target/{arch}-{fixture}.o")
            obj.write_bytes(subprocess.check_output(["target/test-section", arch, key, path, *opts]))
            assert not subprocess.check_output(["nm", "-u", obj])
    print("Loop-local closures and one- and two-iteration overlaps checked")


def owned_section(fixture, function):
    # The owning variant follows main. Bound this fixture by the end of
    # its cleanup pad and the two absent paired-body labels.
    archive = Path(f"target/{fixture}.ccoil").read_bytes()
    data = archive[archive.index(b"CNMIR"):]
    offset = 10
    for _ in range(struct.unpack_from("<I", data, 6)[0]):
        offset += 4 + struct.unpack_from("<I", data, offset)[0] + 17
    name = function + "$own"
    start = data.index(struct.pack("<I", len(name)) + name.encode(), offset)
    pad = data.index((function + "$pad").encode(), start)
    end = data.index(b"\xff" * 8, pad) + 8
    section = data[:offset] + struct.pack("<I", 1) + data[start:end]
    return name, section


def owned_arithmetic():
    name, data = owned_section("owned_arithmetic", "ratio")
    path = Path("target/owned-arithmetic.cnmir")
    path.write_bytes(data)
    opts = ["--coil-unwind", "report_panic", "--defer", "queue_cleanup"]
    source = Path("testing/owned_arithmetic.coil").read_bytes()
    for arch in ("x86_64", "aarch64", "riscv64"):
        run = subprocess.run(["target/test-section", arch, name, path, *opts],
                             capture_output=True, check=True)
        obj = Path(f"target/{arch}-owned-arithmetic.o")
        obj.write_bytes(run.stdout)
        rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
        assert [source[r[4]:r[5]].strip() for r in rows] == [b"flags[0]", b"x / y", b"x / y + x"]
        assert b"!owners" not in subprocess.check_output(["nm", "-u", obj])
    reject(data, "unsupported owning MIR instruction", name, *opts[:2])
    div = struct.pack("<BBBIII", 3, 3, 0, 9, 1, 2)
    assert data.count(div) == 1
    # Exercise the remaining checked operations and a binary operation
    # that cannot trap. Only the latter should lose its site.
    unary = struct.pack("<BBII", 5, 0, 9, 1)
    variants = [struct.pack("<BBBIII", 3, op, 0, 9, 1, 2) for op in (1, 2, 4, 8, 9)]
    for replacement in [unary, *variants, struct.pack("<BBBIII", 3, 5, 0, 9, 1, 2)]:
        path.write_bytes(data.replace(div, replacement))
        run = subprocess.run(["target/test-section", "x86_64", name, path, *opts],
                             capture_output=True, check=True)
        assert len(run.stderr.splitlines()) == (2 if replacement[1] == 5 else 3)
    path.write_bytes(data)


def owned_power():
    name, data = owned_section("owned_power", "powered")
    path = Path("target/owned-power.cnmir")
    path.write_bytes(data)
    opts = ["--coil-unwind", "report_panic", "--defer", "queue_cleanup"]
    source = Path("testing/owned_power.coil").read_bytes()
    reject(data, "unsupported owning MIR instruction", name, *opts[:2])
    for arch in ("x86_64", "aarch64", "riscv64"):
        run = subprocess.run(["target/test-section", arch, name, path, *opts],
                             capture_output=True, check=True)
        Path(f"target/{arch}-owned-power.o").write_bytes(run.stdout)
        rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
        assert [source[r[4]:r[5]].strip() for r in rows] == [b"flags[0]", b"x ** y"]


def text_writes():
    header, bodies = fixture_bodies("text_rows")
    section = header + struct.pack("<I", 1) + bodies["write_text"]
    path = Path("target/text_rows.cnmir")
    path.write_bytes(section)
    opts = ["--coil-unwind", "report_panic", "--defer", "queue_cleanup"]
    source = Path("adapters/fixtures/text_rows.coil").read_bytes()
    for arch in ("x86_64", "aarch64", "riscv64"):
        run = subprocess.run(["target/test-section", arch, "write_text", path, *opts],
                             capture_output=True, check=True)
        Path(f"target/{arch}-text_rows.o").write_bytes(run.stdout)
        site, body, _, _, start, end, _ = map(int, run.stderr.split())
        assert site == body == 0 and source[start:end] == b"xs[i] = v"
    keep = struct.pack("<BIBIBII", 28, 5, 0, 245, 0, 1, 2)
    store = struct.pack("<BIIIIB", 61, 3, 0, 1, 5, 0)
    assert section.count(keep) == section.count(store) == 1
    for host, arg in [(244, 2), (245, 0)]:
        bad = struct.pack("<BIBIBII", 28, 5, 0, host, 0, 1, arg)
        reject(section.replace(keep, bad), "unexpected MIR cleanup word", "write_text", *opts)
    # Never store the input after string_keep may have consumed it.
    reject(section.replace(store, struct.pack("<BIIIIB", 61, 3, 0, 1, 2, 0)),
           "unexpected MIR cleanup word", "write_text", *opts)


def managed_calls():
    header, bodies = fixture_bodies("products")
    label, = struct.unpack_from("<I", bodies["element"], 8 + len("element"))
    call = struct.pack("<BIBIIIII", 8, 7, 0, 0, label, 2, 0, 1)
    assert bodies["pick"].count(call) == 1
    # Both orders must reject an integer/handle swap even though the
    # lowered signatures are identical. A missing callee cannot be linked.
    names = ["pick", "element", "ordinate", "enabled"]
    for order in (names, names[::-1], ["pick", "ordinate", "enabled"]):
        data = header + struct.pack("<I", len(order)) + b"".join(bodies[n] for n in order)
        if "element" not in order:
            reject(data, "unbound MIR call target", ",".join(order), "--coil-rc")
            continue
        swapped = call[:-8] + struct.pack("<II", 1, 0)
        reject(data.replace(call, swapped), "managed MIR call signature mismatch",
               ",".join(order), "--coil-rc")

    # A Boolean in a returned pair occupies an I64 word. Its source
    # type still has to agree in both archive orders.
    label, = struct.unpack_from("<I", bodies["active_words"], 8 + len("active_words"))
    pair = struct.pack("<BIB5I", 8, 2, 1, 3, 0, label, 1, 0)
    for order in (["active_words", "active_or"], ["active_or", "active_words"]):
        data = header + struct.pack("<I", 2) + b"".join(bodies[n] for n in order)
        assert data.count(pair) == 1
        # Change the producer's second result and its load to I64. Both
        # bodies are independently valid, only the contract is wrong.
        def shape(high):
            return struct.pack("<I3BII2BIB", 3, 3, 0, high, 1, 0, 0, high, 0, 1)
        assert data.count(shape(2)) == 1
        reject(data.replace(shape(2), shape(0)), "managed MIR call signature mismatch",
               ",".join(order), "--coil-rc")
        for extra, high, more, message in [
            (1, 0, 0, "unsupported MIR type 3"),
            (1, 3, 1, "more than two managed MIR call results"),
            (2, 3, 0, "invalid managed MIR call result layout"),
        ]:
            bad = struct.pack("<BIB5I", 8, 2, extra, high, more, label, 1, 0)
            reject(data.replace(pair, bad), message, ",".join(order), "--coil-rc")

    # Final exhaustive arms use the same fixed-size fields as checked
    # product reads but can only bind a consecutive prefix of one input.
    def fields(tag, dst=2, source=0, slot=1):
        return struct.pack("<B3IB3I", tag, 1, 0, 0, tag, dst, source, slot)
    data = header + struct.pack("<I", 1) + bodies["point_words"]
    assert data.count(fields(11)) == 1
    path = Path("target/final-payload.cnmir")
    path.write_bytes(data.replace(fields(11), fields(18)))
    subprocess.check_output(["target/test-section", "x86_64", "point_words", path, "--coil-rc"])
    for bad in (fields(18, dst=1), fields(18, source=1), fields(18, slot=2)):
        reject(data.replace(fields(11), bad), "invalid MIR match payload binding",
               "point_words", "--coil-rc")


def lane_rows(header, bodies):
    prefix = header + struct.pack("<I", 1)
    data = prefix + bodies["add_row"]
    opts = ("add_row", "--coil-unwind", "panic", "--defer", "queue_cleanup")
    first = struct.pack("<BII3Q", 48, 2, 1, 0, 2, 0)
    second = struct.pack("<BII3Q", 48, 6, 5, 0, 2, 0)
    push = struct.pack("<B3I", 17, 8, 0, 6)
    release = struct.pack("<BIIB", 53, 14, 4, 0)
    assert data.count(first) == data.count(second + push) == data.count(release) == 1
    reject(data.replace(first, struct.pack("<BII3Q", 48, 2, 1, 0, 1, 0)),
           "unsupported MIR row payload mask", *opts)
    reject(data.replace(second, struct.pack("<BII3Q", 48, 6, 5, 0, 0, 0)),
           "inconsistent MIR row payload mask", *opts)
    for old, bad in [
        (first, struct.pack("<BII3Q", 48, 2, 1, 1, 2, 0)),
        (second, struct.pack("<BII3Q", 48, 6, 1, 0, 2, 0)),
        (push, struct.pack("<B3I", 17, 8, 0, 1)),
        (release, struct.pack("<BIIB", 53, 14, 1, 0)),
    ]:
        reject(data.replace(old, bad), "unexpected MIR cleanup word", *opts)
    for hook in ("coil_native_lanes_to_words", "coil_native_cow", "coil_native_store_index"):
        reject(data, "invalid MIR unwind symbol", "add_row", "--coil-unwind", hook)
    data = prefix + bodies["clear_cell"]
    opts = ("clear_cell", "--coil-unwind", "panic", "--defer", "queue_cleanup")
    for fmt, good, bad in [
        ("<B3I", (11, 10, 0, 0), (11, 10, 0, 1)),
        ("<B3IB", (9, 11, 10, 1, 0), (9, 11, 7, 1, 0)),
        ("<B3IB", (9, 11, 10, 1, 0), (9, 11, 10, 2, 0)),
        ("<BIIB", (52, 16, 11, 0), (52, 16, 8, 0)),
    ]:
        old = struct.pack(fmt, *good)
        assert data.count(old) == 1
        reject(data.replace(old, struct.pack(fmt, *bad)), "unexpected MIR cleanup word", *opts)
    point = struct.pack("<BII", 15, 9, 8)
    assert data.count(point) == 1
    reject(data.replace(point, struct.pack("<BII", 15, 9, 5)),
           "invalid MIR mutation safepoint", *opts)
    data = prefix + bodies["clear_entry"]
    opts = ("clear_entry", "--coil-unwind", "panic", "--defer", "queue_cleanup")
    retain = struct.pack("<BIIB", 52, 10, 5, 0)
    store = struct.pack("<B6I3Q", 46, 8, 5, 2, 3, 3, 0, 0, 2, 0)
    assert data.count(retain) == data.count(store) == 1
    reject(data.replace(retain, struct.pack("<BIIB", 52, 10, 0, 0)),
           "expected retained MIR detached row", *opts)
    for row, payload, present, error in [
        (0, 3, 3, "unexpected MIR cleanup word"),
        (5, 2, 3, "invalid MIR option store"),
        (5, 3, 2, "invalid MIR option store"),
    ]:
        bad = struct.pack("<B6I3Q", 46, 8, row, 2, payload, present, 0, 0, 2, 0)
        reject(data.replace(store, bad), error, *opts)
    data = prefix + bodies["get_item"]
    read = struct.pack("<B5I3Q", 45, 4, 5, 0, 3, 2, 0, 0, 0)
    assert data.count(read) == 1
    reject(data.replace(read, struct.pack("<B5I3Q", 45, 4, 5, 0, 0, 2, 0, 0, 0)),
           "wrong MIR borrowed lane row", "get_item", "--coil-unwind", "panic")


def lane_writes(header, bodies):
    prefix = header + struct.pack("<I", 1)
    args = ("--coil-unwind", "panic")
    data = header + struct.pack("<I", 2) + bodies["select_choices"] + bodies["choice"]
    opts = ("select_choices,choice", *args, "--defer", "queue_cleanup")
    push = struct.pack("<B5I3Q", 47, 16, 21, 14, 15, 0, 0, 2, 0)
    drops = struct.pack("<BIIBBIIB", 53, 30, 14, 0, 53, 31, 15, 0)
    assert data.count(push + drops) == 1
    reject(data.replace(push, struct.pack("<B5I3Q", 47, 16, 21, 15, 14, 0, 0, 2, 0)),
           "wrong MIR option push operands", *opts)
    reject(data.replace(push, struct.pack("<B5I3Q", 47, 16, 21, 14, 15, 0, 0, 1, 0)),
           "unsupported MIR lane write shape", *opts)
    reject(data.replace(drops, struct.pack("<BIIBBIIB", 53, 30, 14, 0, 53, 31, 14, 0)),
           "unexpected MIR cleanup word", *opts)
    # A callee with the same signature but no pair retain cannot transfer two owners.
    read = struct.pack("<B5I3Q", 45, 2, 3, 0, 0, 1, 0, 0, 0)
    keeps = struct.pack("<BIIBBIIB", 52, 4, 2, 0, 52, 5, 3, 0)
    body = struct.pack("<I", 3) + read + keeps
    assert data.count(body) == 1
    reject(data.replace(body, struct.pack("<I", 1) + read), "unproven MIR lane pair transfer", *opts)
    # Forwarding is valid only when both fields come from the same
    # final call and every reachable producer has safe return arms.
    names = ("gather_choices", "forward_choice", "choice_or_none")
    data = header + struct.pack("<I", len(names)) + b"".join(bodies[n] for n in names)
    opts = (",".join(names), *args, "--defer", "queue_cleanup")
    def pair_return(x, y):
        return struct.pack("<BBIBII", 2, 1, x, 1, y, 0)
    forwarded = pair_return(8, 9)
    scalar = struct.pack("<BQI", 0, 1, 4) + pair_return(4, 4)
    assert data.count(forwarded) == data.count(scalar) == 1
    for bad in [pair_return(9, 8), pair_return(8, 8), pair_return(1, 9)]:
        reject(data.replace(forwarded, bad), "unproven MIR lane pair transfer", *opts)
    for bad in [pair_return(1, 4), pair_return(4, 1)]:
        reject(data.replace(scalar, scalar[:13] + bad), "unproven MIR lane pair transfer", *opts)
    # A raw parameter on one arm conflicts with the retained result of
    # a different function on another arm, regardless of archive order.
    zero_some = pair_return(4, 5)
    assert data.count(zero_some) == 1
    reject(data.replace(zero_some, pair_return(1, 5)), "unproven MIR lane pair transfer", *opts)
    names = ("mixed_choice", "forward_mixed", "gather_mixed", "matches_mixed")
    data = header + struct.pack("<I", len(names)) + b"".join(bodies[n] for n in names)
    opts = (",".join(names), *args, "--defer", "queue_cleanup")
    reject(data, "unproven MIR lane pair transfer", *opts)
    mixed = ("--mixed-pairs", "private_")
    reject(data, "invalid MIR pair plan", opts[0], *args, *mixed)
    reject(data, "conflicting MIR pair hook", opts[0], *args,
           "--defer", "private_forward_mixed", *mixed)
    # The source map names archive bodies only. A row for the first
    # appended implementation cannot override its producer's location.
    bogus = Path("target/rejected-mixed.tsv")
    bogus.write_text(f"{len(names)}\t-1\t1\t1\tbogus.coil\n")
    reject(data, "invalid source map body", *opts, *mixed, "--line-map", bogus)
    # A mixed call still has to forward the complete pair in order.
    assert data.count(forwarded) == 1
    reject(data.replace(forwarded, pair_return(1, 9)),
           "unproven MIR lane pair transfer", *opts, *mixed)
    # A lane read missing the two keeps cannot claim either mode.
    read = struct.pack("<B5I3Q", 45, 6, 7, 0, 0, 5, 0, 0, 0)
    keeps = struct.pack("<BIIBBIIB", 52, 10, 6, 0, 52, 11, 7, 0)
    zero = struct.pack("<BQI", 0, 0, 5)
    body = struct.pack("<I", 4) + zero + read + keeps
    assert data.count(body) == 1
    reject(data.replace(body, struct.pack("<I", 2) + zero + read),
           "unproven MIR lane pair transfer", *opts, *mixed)
    names = ("positive_value", "forward_positive", "collect_options")
    data = header + struct.pack("<I", len(names)) + b"".join(bodies[n] for n in names)
    opts = (",".join(names), *args, "--defer", "queue_cleanup")
    some = pair_return(0, 4)
    assert data.count(some) == 1
    reject(data.replace(some, pair_return(0, 0)), "unproven MIR lane pair transfer", *opts)
    names = ("adjusted", "collect_adjusted")
    data = header + struct.pack("<I", len(names)) + b"".join(bodies[n] for n in names)
    opts = (",".join(names), *args, "--defer", "queue_cleanup")
    # Replace the mask with an unrelated load. Its result flows through
    # three arithmetic operations and only one of the phi predecessors.
    mask = struct.pack("<BQI", 0, 4294967295, 7)
    assert data.count(mask) == 1
    reject(data.replace(mask, struct.pack("<B3I", 11, 7, 0, 0)),
           "unproven MIR lane pair transfer", *opts)
    data = prefix + bodies["collect_pairs"]
    opts = ("collect_pairs", *args, "--defer", "queue_cleanup")
    home = struct.pack("<BBB2IB3I", 6, 2, 0, 23, 17, 34, 24, 1, 23)
    clear = struct.pack("<B3I", 34, 26, 1, 25)
    reserve = struct.pack("<BIBIB3I", 28, 4, 0, 113, 0, 2, 2, 1)
    assert data.count(home) == data.count(clear) == data.count(reserve) == 1
    reject(data.replace(home, struct.pack("<BBB2IB3I", 6, 2, 0, 23, 2, 34, 24, 1, 23)),
           "wrong MIR builder home owner", *opts)
    reject(data.replace(home, struct.pack("<BBB2IB3I", 6, 2, 0, 23, 17, 34, 24, 0, 23)),
           "invalid MIR builder home", *opts)
    reject(data.replace(clear, struct.pack("<B3I", 34, 26, 0, 25)),
           "wrong MIR builder home clear", *opts)
    reject(data.replace(clear, struct.pack("<B3I", 34, 26, 1, 14)),
           "invalid MIR builder clear", *opts)
    for host, vector, capacity in [(114, 2, 1), (113, 0, 1), (113, 2, 14)]:
        bad = struct.pack("<BIBIB3I", 28, 4, 0, host, 0, 2, vector, capacity)
        reject(data.replace(reserve, bad), "unexpected MIR cleanup word", *opts)
    names = ("matches_choice", "choice")
    data = header + struct.pack("<I", len(names)) + b"".join(bodies[n] for n in names)
    opts = (",".join(names), *args, "--defer", "queue_cleanup")
    tag = struct.pack("<BIIB", 53, 14, 6, 0)
    assert data.count(tag) == 1
    reject(data.replace(tag, struct.pack("<BIIB", 53, 14, 5, 0)),
           "unexpected MIR cleanup word", *opts)
    for token in (15, 16, 17):
        drop = struct.pack("<BIIB", 53, token, 5, 0)
        assert data.count(drop) == 1
        reject(data.replace(drop, struct.pack("<BIIB", 53, token, 3, 0)),
               "expected MIR comparison payload release", *opts)
    branch = struct.pack("<B3I", 1, 10, 3, 4)
    assert data.count(branch) == 1
    reject(data.replace(branch, struct.pack("<B3I", 1, 10, 4, 4)),
           "shared MIR option comparison arm", *opts)
    # Omit the release on the unequal-tag edge and return immediately.
    arm = struct.pack("<IIBIIBBQI", 1, 2, 53, 15, 5, 0, 2, 0, 8)
    jump = struct.pack("<BI", 0, 5)
    assert data.count(arm + jump) == 1
    bad = struct.pack("<IIBQIBBIBI", 1, 1, 2, 0, 8, 2, 1, 8, 0, 0)
    reject(data.replace(arm + jump, bad), "unreleased MIR comparison payload", *opts)
    names = ("positive_value", "forward_positive", "refresh_table")
    data = header + struct.pack("<I", len(names)) + b"".join(bodies[n] for n in names)
    opts = (",".join(names), *args, "--defer", "queue_cleanup")
    field = struct.pack("<B3I", 11, 42, 0, 0)
    read = struct.pack("<B5I3Q", 45, 46, 47, 0, 44, 45, 0, 0, 0)
    assert data.count(field) == data.count(read) == 1
    # The common read cannot reuse an owner released in the builder
    # or a field borrowed only on the bypass edge.
    for source, error in [(32, "inactive MIR element"), (36, "expected rooted MIR element read")]:
        reject(data.replace(field, struct.pack("<B3I", 11, 42, source, 0)), error, *opts)
    reject(data.replace(read, struct.pack("<B5I3Q", 45, 46, 47, 0, 42, 45, 0, 0, 0)),
           "wrong MIR borrowed lane row", *opts)
    names = ("positive_value", "forward_positive", "schedule")
    data = header + struct.pack("<I", len(names)) + b"".join(bodies[n] for n in names)
    opts = (",".join(names), *args, "--defer", "queue_cleanup")
    # Each mutation must reload its own field and use that exact vector.
    for fmt, good, bad in [
        ("<B3I", (11, 44, 0, 2), (11, 44, 0, 1)),
        ("<B3I", (17, 46, 44, 1), (17, 46, 36, 1)),
        ("<B3I", (11, 51, 0, 1), (11, 51, 2, 1)),
        ("<B4IB", (55, 52, 51, 1, 50, 0), (55, 52, 44, 1, 50, 0)),
    ]:
        old = struct.pack(fmt, *good)
        assert data.count(old) == 1
        reject(data.replace(old, struct.pack(fmt, *bad)), "unexpected MIR cleanup word", *opts)
    push = struct.pack("<B3I", 17, 46, 44, 1)
    reject(data.replace(push, struct.pack("<B3I", 17, 46, 44, 2)), "unsupported MIR type", *opts)
    # Move the append to the builder exit before either owner is released.
    start = struct.pack("<IIBQI", 4, 16, 0, 0, 85)
    unique = struct.pack("<BIIBI", 14, 42, 0, 1, 2)
    append = unique + struct.pack("<B3I", 11, 44, 0, 2) + push
    source = struct.pack("<II", 6, 7) + append
    assert data.count(start) == data.count(source) == 1
    bad = data.replace(source, struct.pack("<II", 6, 4))
    bad = bad.replace(start, struct.pack("<II", 4, 19) + append + start[8:])
    reject(bad, "overlapping MIR vector update", *opts)
    names = ("positive_value", "forward_positive", "save_table")
    data = header + struct.pack("<I", len(names)) + b"".join(bodies[n] for n in names)
    opts = (",".join(names), *args, "--defer", "queue_cleanup")
    field = struct.pack("<B3I", 11, 28, 0, 0)
    store = struct.pack("<B4IB", 12, 30, 28, 1, 26, 0)
    clear = struct.pack("<B3I", 34, 62, 2, 61)
    drop = struct.pack("<BIIB", 53, 57, 28, 0)
    assert data.count(field) == data.count(store) == data.count(clear + drop) == 1
    for old, bad, error in [
        (field, struct.pack("<B3I", 11, 28, 2, 0), "wrong MIR builder destination field"),
        (field, struct.pack("<B3I", 11, 28, 0, 1), "wrong MIR builder destination field"),
        (store, struct.pack("<B4IB", 12, 30, 0, 1, 26, 0), "wrong MIR builder store target"),
        (clear, struct.pack("<B3I", 34, 62, 1, 61), "wrong MIR builder input clear"),
        (drop, struct.pack("<BIIB", 53, 57, 8, 0), "unexpected MIR cleanup word"),
    ]:
        reject(data.replace(old, bad), error, *opts)
    data = prefix + bodies["build_line"]
    opts = ("build_line", *args, "--defer", "queue_cleanup")
    field = struct.pack("<B3I", 11, 6, 0, 1)
    keep = struct.pack("<BIIB", 52, 23, 6, 0)
    alias = struct.pack("<BBBII", 6, 2, 0, 24, 6)
    clear = struct.pack("<B3I", 34, 34, 1, 33)
    drop = struct.pack("<BIIB", 53, 30, 6, 0)
    assert data.count(field + keep + alias) == data.count(clear + drop) == 1
    for old, bad, error in [
        (field, struct.pack("<B3I", 11, 6, 3, 1), "expected borrowed MIR builder input object"),
        (keep, struct.pack("<BIIB", 52, 23, 1, 0), "unexpected MIR cleanup word"),
        (alias, struct.pack("<BBBII", 6, 2, 0, 24, 1), "wrong MIR builder input home"),
        (clear, struct.pack("<B3I", 34, 34, 2, 33), "wrong MIR builder input clear"),
        (drop, struct.pack("<BIIB", 53, 30, 1, 0), "unexpected MIR cleanup word"),
    ]:
        reject(data.replace(old, bad), error, *opts)
    # A return of the builder cannot also transfer its retained input.
    tail = struct.pack("<II", 3, 3) + struct.pack("<BQI", 0, 0, 33) + clear + drop
    assert data.count(tail) == 1
    reject(data.replace(tail, struct.pack("<II", 3, 0)), "unreleased MIR builder input", *opts)
    data = prefix + bodies["save_pairs"]
    opts = ("save_pairs", *args, "--defer", "queue_cleanup")
    box = struct.pack("<BII3Q", 48, 19, 25, 0, 0, 0)
    store = struct.pack("<B4IB", 12, 23, 0, 1, 19, 0)
    drop = struct.pack("<BIIB", 53, 39, 25, 0)
    assert data.count(box + store) == data.count(drop) == 1
    # Keep the release consistent with the stale pre-loop handle.
    stale = data.replace(box, struct.pack("<BII3Q", 48, 19, 4, 0, 0, 0))
    reject(stale.replace(drop, struct.pack("<BIIB", 53, 39, 4, 0)),
           "inactive MIR builder conversion", *opts)
    for old, bad, error in [
        (box, struct.pack("<BII3Q", 48, 19, 25, 0, 2, 0), "inconsistent MIR builder masks"),
        (store, struct.pack("<B4IB", 12, 23, 25, 1, 19, 0), "borrowed MIR reference"),
        (store, struct.pack("<B4IB", 12, 23, 0, 1, 25, 0), "unexpected MIR cleanup word"),
        (store, store[:-1] + bytes([2]), "invalid MIR index flag"),
        (drop, struct.pack("<BIIB", 53, 39, 4, 0), "unexpected MIR cleanup word"),
    ]:
        reject(data.replace(old, bad), error, *opts)
    data = prefix + bodies["maybe_pairs"]
    opts = ("maybe_pairs", *args, "--defer", "queue_cleanup")
    branch = struct.pack("<B3I", 1, 3, 5, 1)
    done = struct.pack("<BBIBI", 2, 1, 23, 0, 0)
    empty = struct.pack("<BBIBI", 2, 1, 4, 0, 0)
    assert data.count(branch) == data.count(done) == data.count(empty) == 1
    reject(data.replace(empty, done), "wrong MIR lane builder return", *opts)
    # Force both allocations to execute along one path.
    bad = data.replace(branch, struct.pack("<B3I", 1, 3, 1, 1))
    reject(bad.replace(done, struct.pack("<BI", 0, 5)), "overlapping MIR lane builders", *opts)
    data = prefix + bodies["build_pairs"]
    opts = ("build_pairs", *args, "--defer", "queue_cleanup")
    phi = struct.pack("<BB6I", 7, 3, 14, 2, 0, 1, 2, 9)
    push = struct.pack("<B5I3Q", 47, 9, 14, 4, 0, 0, 0, 0, 0)
    ret = struct.pack("<BBIBI", 2, 1, 14, 0, 0)
    assert data.count(phi) == data.count(push) == data.count(ret) == 1
    reject(data.replace(phi, phi[:-4] + struct.pack("<I", 1)),
           "wrong MIR lane builder phi input", *opts)
    reject(data.replace(push, struct.pack("<B5I3Q", 47, 9, 1, 4, 0, 0, 0, 0, 0)),
           "inactive MIR lane builder", *opts)
    reject(data.replace(ret, struct.pack("<BBIBI", 2, 1, 1, 0, 0)),
           "wrong MIR lane builder return", *opts)
    reject(data.replace(phi, phi[:-4] + struct.pack("<I", 4)),
           "expected MIR lane builder handle", *opts)
    data = prefix + bodies["make_pairs"]
    alloc = struct.pack("<BIBQBI", 16, 2, 9, 0, 0, 4)
    assert data.count(alloc) == 1
    for mask, more, count, error in [
        (1 << 63, 0, 4, "unsupported MIR lane allocation shape"),
        (0, 1, 4, "invalid MIR lane word count"),
        (0, 15, 4, "unsupported MIR lane allocation shape"),
        (0, 0, 3, "invalid MIR lane word count"),
        (0, 0, 12290, "invalid MIR lane word count"),
    ]:
        bad = struct.pack("<BIBQBI", 16, 2, 9, mask, more, count)
        reject(data.replace(alloc, bad), error, "make_pairs", *args)
    for name, tag, fields, helper in [
        ("append_pair", 47, [3, 0, 1, 2], "coil_native_lane_push"),
        ("replace_pair", 46, [3, 0, 1, 2, 2], "coil_native_lane_store"),
    ]:
        data = prefix + bodies[name]
        inst = struct.pack("<B" + "I" * len(fields), tag, *fields)
        shape = struct.pack("<I3Q", 0, 0, 0, 0)
        assert data.count(inst + shape) == 1
        for offset in (0, 11, 19, 27):
            bad = bytearray(shape)
            bad[offset] = 1
            # A count of one consumes the next zero as an extra field ID.
            # v0 is the destination and cannot be its own managed field.
            error = ("expected independent borrowed MIR lane reference" if offset == 0
                     else "unsupported MIR lane write shape")
            reject(data.replace(inst + shape, inst + bad), error, name, *args)
        reject(data.replace(inst, inst[:5] + struct.pack("<I", 1) + inst[9:]),
               "borrowed MIR reference", name, *args)
        reject(data, "invalid MIR unwind symbol", name, "--coil-unwind", helper)


def lane_reads():
    header, bodies = fixture_bodies("lanes")
    lane_rows(header, bodies)
    lane_writes(header, bodies)
    data = header + struct.pack("<I", 1) + bodies["choice"]
    options = ("choice", "--coil-unwind", "panic")
    read = struct.pack("<B5I3Q", 45, 2, 3, 0, 0, 1, 0, 0, 0)
    assert data.count(read) == 1
    for args, error in [
        ((2, 2, 0, 0, 1), "invalid MIR lane result list"),
        ((2, 3, 1, 0, 1), "borrowed MIR reference"),
        ((2, 3, 0, 1, 1), "borrowed MIR reference"),
        ((2, 3, 0, 0, 0), "unsupported MIR type"),
    ]:
        reject(data.replace(read, struct.pack("<B5I3Q", 45, *args, 0, 0, 0)), error, *options)
    for i in range(3):
        shape = [0, 0, 0]
        shape[i] = 1 << 63
        reject(data.replace(read, read[:21] + struct.pack("<3Q", *shape)),
               "unsupported MIR lane shape", *options)
    keep = struct.pack("<BIIB", 52, 5, 3, 0)
    ret = struct.pack("<BBIBII", 2, 1, 2, 1, 3, 0)
    assert data.count(keep + ret) == 1
    reject(data.replace(keep, struct.pack("<BIIB", 52, 5, 2, 0)),
           "unexpected MIR cleanup word", *options)
    reject(data.replace(ret, struct.pack("<BBIBII", 2, 1, 3, 1, 2, 0)),
           "wrong retained MIR lane result", *options)
    reject(data, "invalid MIR unwind symbol", "choice", "--coil-unwind", "coil_native_lane_index")
    data = header + struct.pack("<I", 2) + bodies["choice_or"] + bodies["choice"]
    compare = struct.pack("<BBBIII", 4, 4, 0, 5, 3, 4)
    release = struct.pack("<BIIB", 53, 7, 3, 0)
    assert data.count(compare + release) == 1
    reject(data.replace(compare, struct.pack("<BIIB", 53, 5, 3, 0)),
           "invalid MIR pair word release", "choice_or,choice", "--coil-rc")


def constructors():
    header, bodies = fixture_bodies("construct")
    prefix = header + struct.pack("<I", 1)
    data = prefix + bodies["sample"]
    alloc = struct.pack("<BIB4I", 16, 3, 3, 1, 3, 0, 21)
    retain = struct.pack("<BIIB", 52, 8, 3, 0)
    field = struct.pack("<BIIII", 54, 6, 3, 1, 1)
    for old, new, error in [
        (alloc, struct.pack("<BIB4I", 16, 3, 3, 1, 4, 0, 21), "initializer count"),
        (alloc, struct.pack("<BIB4I", 16, 3, 3, 1, 3, 0, 22), "scalar initializer"),
        (retain, bytes([53]) + retain[1:], "unexpected MIR tag"),
        (retain, struct.pack("<BIIB", 52, 8, 2, 0), "unexpected MIR cleanup word"),
        (field, struct.pack("<BIIII", 54, 6, 2, 1, 1), "initializer target"),
        (field, struct.pack("<BIIII", 54, 6, 3, 1, 0), "initializer value or slot"),
        (field, struct.pack("<BIIII", 54, 6, 3, 0, 1), "initializer value or slot"),
        (field, bytes([62]) + field[1:], "unsupported MIR object initializer"),
    ]:
        assert data.count(old) == 1
        reject(data.replace(old, new), error, "sample", "--coil-rc")
    data = prefix + bodies["pair"]
    field = struct.pack("<BIIII", 13, 4, 2, 0, 0)
    assert data.count(field) == 1
    reject(data.replace(field, struct.pack("<BIIII", 13, 4, 2, 2, 0)),
           "expected borrowed MIR reference argument", "pair", "--coil-rc")
    alloc = struct.pack("<BIB4I", 16, 2, 3, 2, 2, 0, 10)
    assert data.count(alloc) == 1
    reject(data.replace(alloc, alloc[:-4] + struct.pack("<I", 9)),
           "object reference layout", "pair", "--coil-rc")
    data = prefix + bodies["saved"]
    alloc = struct.pack("<BIB5I", 16, 2, 2, 2, 2, 0, 1, 6)
    assert data.count(alloc) == 1
    for count, first, second, kinds, error in [
        (17, 0, 1, 6, "constructor size"),
        (0, 0, 1, 6, "constructor size"),
        (2, 2, 1, 6, "payload value"),
        (2, 0, 9, 6, "payload value"),
        (2, 0, 1, 5, "payload layout"),
        (2, 0, 1, 10, "payload layout"),
        (2, 0, 1, 22, "payload layout"),
    ]:
        changed = struct.pack("<BIB5I", 16, 2, 2, 2, count, first, second, kinds)
        reject(data.replace(alloc, changed), error, "saved", "--coil-rc")
    # When no metadata is present the runtime ABI derives it from MIR types.
    path = Path("target/enum-kinds.cnmir")
    def emit(source):
        path.write_bytes(source)
        return subprocess.check_output(["target/test-section", "x86_64", "saved",
                                        path, "--coil-rc"])
    assert emit(data) == emit(data.replace(alloc, alloc[:-4] + bytes(4)))

    # Tuple allocation is an enum payload with the reserved tuple tag.
    data = prefix + bodies["bundle"]
    layout = struct.pack("<BIB8I", 16, 4, 2, 0xffffffff, 5, 0, 1, 2, 3, 0, 598)
    assert data.count(layout) == 1
    reject(data.replace(layout, layout[:-4] + struct.pack("<I", 597)),
           "payload layout", "bundle", "--coil-rc")
    data = prefix + bodies["contains_event"]
    options = ("contains_event", "--coil-unwind", "panic", "--defer", "queue_cleanup")
    reject(data, "expected MIR index or length", "contains_event", "--coil-unwind", "panic")
    compare = struct.pack("<B3IB", 21, 9, 7, 1, 0)
    clear = struct.pack("<BQI", 0, 0, 21) + struct.pack("<B3I", 34, 22, 0, 21)
    release = struct.pack("<BIIB", 53, 20, 7, 0)
    assert data.count(compare + clear + release) == 1
    reject(data.replace(compare + clear + release, clear + release + compare),
           "inactive MIR element", *options)
    reject(data.replace(release, struct.pack("<BIIB", 53, 20, 1, 0)),
           "wrong MIR element release home", *options)
    reject(data.replace(clear, struct.pack("<BQI", 0, 1, 21) + clear[13:]),
           "invalid MIR element clear", *options)
    # Omit the clear and decrement on both successors of the comparison.
    loop = struct.pack("<IIB3IB", 2, 8, 9, 7, 0, 4, 1)
    assert data.count(loop) == 1
    dangling = data.replace(loop, struct.pack("<IIB3IB", 2, 5, 9, 7, 0, 4, 1))
    reject(dangling.replace(clear + release, b""), "ownership at join", *options)
    data = prefix + bodies["overlap"]
    options = ("overlap", "--coil-unwind", "panic", "--defer", "queue_cleanup")
    store = struct.pack("<B3I", 34, 39, 1, 38)
    clear = struct.pack("<B3I", 34, 43, 1, 42)
    assert data.count(store) == data.count(clear) == 1
    reject(data.replace(clear, struct.pack("<B3I", 34, 43, 0, 42)),
           "wrong MIR element release home", *options)
    for slot, error in [(0, "unbalanced MIR element ownership"),
                        (2, "invalid MIR element home layout"),
                        (0xffffffff, "invalid MIR element home layout")]:
        collision = data.replace(store, struct.pack("<B3I", 34, 39, slot, 38))
        reject(collision.replace(clear, struct.pack("<B3I", 34, 43, slot, 42)),
               error, *options)
    for name, helper, read, zero, token, release in [
        ("active_total", "positive", struct.pack("<B3I", 11, 13, 7, 0), 26, 27, 25),
        ("sum_heads", "include_row", struct.pack("<B3IB", 9, 12, 7, 1, 0), 25, 26, 24),
    ]:
        data = header + struct.pack("<I", 2) + bodies[name] + bodies[helper]
        clear = struct.pack("<BQI", 0, 0, zero) + struct.pack("<B3I", 34, token, 0, zero)
        drop = clear + struct.pack("<BIIB", 53, release, 7, 0)
        assert data.count(read + drop) == 1, name
        reject(data.replace(read + drop, drop + read), "inactive MIR element",
               name + "," + helper, "--coil-unwind", "panic", "--defer", "queue_cleanup")
    data = header + struct.pack("<I", 2) + bodies["any_positive"] + bodies["positive"]
    options = ("any_positive,positive", "--coil-unwind", "panic", "--defer", "queue_cleanup")
    retain = struct.pack("<BIIB", 52, 16, 7, 0)
    alias = struct.pack("<BBBII", 6, 2, 0, 17, 7)
    home = struct.pack("<B3I", 34, 18, 0, 17)
    drop = struct.pack("<BIIB", 53, 19, 6, 0)
    acquire = retain + alias + home
    assert data.count(acquire + drop) == 1
    reject(data.replace(acquire + drop, drop + acquire), "inactive MIR match owner", *options)
    reject(data.replace(drop, struct.pack("<BIIB", 53, 19, 7, 0)),
           "wrong MIR element release home", *options)
    reject(data.replace(retain + alias, struct.pack("<BIIB", 52, 16, 0, 0)
                        + struct.pack("<BBBII", 6, 2, 0, 17, 0)),
           "expected MIR match payload owner", *options)
    data = prefix + bodies["same_text"]
    compare = struct.pack("<B3IB", 21, 2, 0, 1, 2)
    assert data.count(compare) == 1
    for dst, left, right, flags, error in [
        (2, 0, 1, 4, "invalid MIR equality"),
        (2, 0, 2, 2, "expected borrowed MIR reference"),
        (2, 3, 1, 2, "expected borrowed MIR reference"),
        (0, 0, 1, 2, "unsupported MIR type 3"),
    ]:
        reject(data.replace(compare, struct.pack("<B3IB", 21, dst, left, right, flags)),
               error, "same_text", "--coil-rc")
    for hook in ("coil_native_eq", "coil_native_str_eq"):
        reject(data, "invalid MIR unwind symbol", "same_text", "--coil-unwind", hook)
    data = prefix + bodies["has_payload"]
    literal = struct.pack("<BIB3I", 16, 1, 2, 0, 0, 0)
    compare = struct.pack("<B3IB", 21, 3, 0, 1, 1)
    assert data.count(literal + compare) == 1
    for old, new, error in [
        (literal, struct.pack("<BIB3I", 16, 0, 2, 0, 0, 0), "invalid MIR comparison literal"),
        (literal, struct.pack("<BIB3I", 16, 1, 2, 0, 0, 1), "expected MIR unit variant"),
        (compare, struct.pack("<B3IB", 21, 3, 0, 1, 3), "invalid MIR equality"),
        (compare, struct.pack("<B3IB", 21, 3, 0, 0, 0), "invalid MIR equality"),
        (compare, struct.pack("<B3IB", 21, 3, 1, 1, 0), "invalid MIR equality"),
        (compare, struct.pack("<B3IB", 21, 3, 2, 1, 0), "expected borrowed MIR reference"),
    ]:
        reject(data.replace(old, new), error, "has_payload", "--coil-rc")

    data = prefix + bodies["bundle_choose"]
    release = struct.pack("<BIIB", 53, 11, 1, 0)
    branch = struct.pack("<BIII", 1, 4, 2, 1)
    for old, new, error in [
        (release, bytes([52]) + release[1:], "expected MIR product selector release"),
        (release, struct.pack("<BIIB", 53, 11, 0, 0), "wrong MIR product selector release"),
        (release, struct.pack("<BIIB", 53, 11, 5, 0), "wrong retained MIR return"),
        (release, struct.pack("<BIIB", 53, 8, 1, 0), "duplicate MIR product release token"),
        (branch, struct.pack("<BIII", 1, 4, 2, 2), "invalid MIR product selector branches"),
        (branch, struct.pack("<BIII", 1, 4, 0, 1), "invalid MIR product selector branches"),
    ]:
        assert data.count(old) == 1
        reject(data.replace(old, new), error, "bundle_choose", "--coil-rc")
    data = prefix + bodies["pair_choose"]
    read = struct.pack("<BIII", 11, 7, 3, 0)
    assert data.count(read) == 1
    reject(data.replace(read, struct.pack("<BIII", 11, 7, 5, 0)),
           "expected borrowed MIR product field", "pair_choose", "--coil-rc")
    retain = struct.pack("<BIIB", 52, 8, 7, 0)
    assert data.count(retain) == 1
    reject(data.replace(retain, struct.pack("<BIIB", 52, 8, 3, 0)),
           "expected final retain", "pair_choose", "--coil-rc")
    data = prefix + bodies["bundle_x"]
    read = struct.pack("<BIII", 11, 6, 1, 0)
    assert data.count(read) == 1
    reject(data.replace(read, struct.pack("<BIII", 11, 6, 2, 0)),
           "expected borrowed MIR heap parameter", "bundle_x", "--coil-rc")
    data = prefix + bodies["bundle_first"]
    retain = struct.pack("<BIIB", 52, 6, 1, 0)
    returned = struct.pack("<BBIBI", 2, 1, 1, 0, 0)
    load = struct.pack("<BIII", 11, 5, 0, 4)
    for old, new, error in [
        (retain, struct.pack("<BIIB", 52, 6, 0, 0), "invalid MIR product retain"),
        (retain, struct.pack("<BIIB", 52, 4, 1, 0), "duplicate MIR product retain token"),
        (retain, struct.pack("<BIIB", 52, 6, 1, 1), "unexpected MIR tag"),
        (load, struct.pack("<BIII", 11, 1, 0, 4), "invalid MIR product binding"),
        (returned, struct.pack("<BBIBI", 2, 1, 5, 0, 0), "wrong retained MIR return"),
    ]:
        assert data.count(old) == 1
        reject(data.replace(old, new), error, "bundle_first", "--coil-rc")

    data = prefix + bodies["reading_value"]
    payload = struct.pack("<B3I", 18, 3, 0, 1)
    branch = struct.pack("<B8I", 4, 0, 1, 3, 2, 3, 4, 1, 2)
    assert data.count(payload) == data.count(branch) == 1
    for old, new, error in [
        (payload, struct.pack("<B3I", 18, 2, 0, 1), "match payload binding"),
        (payload, struct.pack("<B3I", 18, 3, 1, 1), "match payload binding"),
        (payload, struct.pack("<B3I", 18, 3, 0, 2), "match payload binding"),
        (branch, bytes([1]) + branch[1:], "missing MIR match terminator"),
        (branch, struct.pack("<B8I", 4, 1, 1, 3, 2, 3, 4, 1, 2), "borrowed MIR reference"),
        (branch, struct.pack("<B8I", 4, 0, 1, 2, 2, 3, 4, 1, 2), "match payload count"),
        (branch, struct.pack("<B8I", 4, 0, 1, 3, 2, 3, 4, 2, 2), "ambiguous MIR match"),
        (branch, struct.pack("<B8I", 4, 0, 1, 3, 2, 3, 4, 7, 2), "match destination"),
    ]:
        reject(data.replace(old, new), error, "reading_value", "--coil-rc")

    # A payload can flow into a phi on the hit edge, but it cannot
    # dominate a return reachable directly from the miss edge.
    start = data.index(branch) + len(branch)
    assert data[start:start + 8] == struct.pack("<II", 1, 0)
    phi = struct.pack("<IBBIIII", 1, 7, 0, 5, 1, 0, 2)
    path = Path("target/match-phi.cnmir")
    path.write_bytes(data[:start + 4] + phi + data[start + 8:])
    subprocess.check_output(["target/test-section", "x86_64", "reading_value", path, "--coil-rc"])
    miss = struct.pack("<IIBBIBI", 2, 0, 2, 1, 1, 0, 0)
    assert data.count(miss) == 1
    reject(data.replace(miss, struct.pack("<IIBBIBI", 2, 0, 2, 1, 2, 0, 0)),
           "does not dominate", "reading_value", "--coil-rc")

    data = prefix + bodies["saved_value"]
    def transfer(token, value, result):
        return struct.pack("<BIIBBBIBI", 52, token, value, 0, 2, 1, result, 0, 0)
    for old, new, error in [
        (transfer(5, 2, 2), transfer(5, 1, 2), "wrong retained MIR return"),
        (transfer(5, 2, 2), transfer(5, 2, 1), "wrong retained MIR return"),
        (transfer(5, 2, 2), transfer(5, 4, 4), "expected final retain"),
        (transfer(6, 1, 1), transfer(6, 2, 2), "does not dominate"),
    ]:
        assert data.count(old) == 1
        reject(data.replace(old, new), error, "saved_value", "--coil-rc")

    # Put the return before its defining match in the serialized order.
    # A new entry jumps past the return to the original branch.
    bindings = struct.pack("<B3IB3I", 18, 2, 0, 0, 18, 3, 0, 1)
    branch = struct.pack("<B7I", 4, 0, 2, 2, 2, 3, 1, 2)
    hit = struct.pack("<II", 1, 1) + transfer(5, 2, 2)
    original = struct.pack("<III", 3, 0, 2) + bindings + branch + hit
    assert data.count(original) == 1
    entry = struct.pack("<IIIBI", 4, 0, 0, 0, 3)
    reordered = entry + hit + struct.pack("<II", 3, 2) + bindings + branch
    path = Path("target/match-return.cnmir")
    path.write_bytes(data.replace(original, reordered))
    subprocess.check_output(["target/test-section", "x86_64", "saved_value", path, "--coil-rc"])

    # Read a reference from the matched object into the unused heap ID
    # v4. Its block can precede the match but must be dominated by a hit.
    read = struct.pack("<BIII", 11, 4, 2, 1)
    child = struct.pack("<II", 1, 2) + read + transfer(5, 4, 4)
    path.write_bytes(data.replace(original, reordered.replace(hit, child)))
    subprocess.check_output(["target/test-section", "x86_64", "saved_value", path, "--coil-rc"])
    miss = struct.pack("<II", 2, 1) + transfer(6, 1, 1)
    wrong = struct.pack("<II", 2, 2) + read + transfer(6, 4, 4)
    assert data.count(miss) == 1
    reject(data.replace(miss, wrong), "does not dominate", "saved_value", "--coil-rc")


def niche_owned_body(archive, name, pad=False):
    # Skip the fixed-width type and label header, then stop after the
    # absent paired body index (two consecutive indices with a cleanup pad).
    key = struct.pack("<I", len(name)) + name.encode()
    start = archive.index(key, archive.index(b"CNMIR"))
    size = 8 if pad else 4
    end = archive.index(b"\xff" * size, start + len(key) + 8) + size
    return archive[start:end]


def relay_checks(header, bodies, options):
    def label(target):
        return struct.unpack_from("<I", bodies[target], len(target) + 8)[0]

    def call(target, first=0, extra=0, dst=3):
        return struct.pack("<BIB6I", 8, dst, extra, 0, label(target), 3, first, 1, 2)

    for suffix, kind, other in [("option", 4, "result"), ("result", 5, "option")]:
        relay = "relay_" + suffix
        pick = "pick_" + suffix
        direct = call(pick)
        ret = struct.pack("<BBIBI", 2, 1, 3, 0, 0)
        types = struct.pack("<I4B", 4, kind, kind, 2, kind)
        assert bodies[relay].count(direct + ret) == bodies[relay].count(types) == 1
        # A consuming entry, a different tag encoding and a borrowed entry
        # all have the same native signature. Test either declaration order.
        for order in (list(bodies), list(reversed(bodies))):
            data = header + struct.pack("<I", len(order)) + b"".join(bodies[n] for n in order)
            for wrong in (call(pick + "$own"), call("pick_" + other)):
                reject(data.replace(direct + ret, wrong + ret), "managed MIR call signature mismatch",
                       ",".join(order), *options)
            wrong = struct.pack("<I4B", 4, 3, kind, 2, kind)
            assert data.count(types) == 1
            reject(data.replace(types, wrong), "managed MIR call signature mismatch",
                   ",".join(order), *options)

        data = header + struct.pack("<I", 2) + bodies[pick] + bodies[relay]
        names = pick + "," + relay
        reject(data.replace(direct, call(pick, first=3)), "expected MIR niche parameter",
               names, *options)
        reject(data.replace(direct, call(pick, extra=1)), "expected single managed MIR call result",
               names, *options)
        wrong = struct.pack("<I4B", 4, kind, kind, 2, 3)
        reject(data.replace(types, wrong), "expected managed MIR call result", names, *options)
        wrong = direct + struct.pack("<BBIBI", 2, 1, 0, 0, 0)
        reject(data.replace(direct + ret, wrong), "wrong retained MIR return", names, *options)

    # One arm returns an owner from a call, the other retains an input.
    # The call result cannot escape to a successor or survive another effect.
    data = header + struct.pack("<I", len(bodies)) + b"".join(bodies.values())
    names = ",".join(bodies)
    for suffix, dst, arg in [("option", 8, 1), ("result", 7, 0)]:
        direct = call("relay_" + suffix, dst=dst)
        ret = struct.pack("<BBIBI", 2, 1, dst, 0, 0)
        retain = struct.pack("<BIIB", 52, dst + 1, arg, 0)
        arm = struct.pack("<II", 1, 1) + direct + ret
        assert data.count(arm) == data.count(retain) == 1
        reject(data.replace(direct + ret, direct + struct.pack("<BI", 0, 2)),
               "expected exactly one retain", names, *options)
        reject(data.replace(direct + ret, direct + struct.pack("<BBIBI", 2, 1, arg, 0, 0)),
               "wrong retained MIR return", names, *options)
        reject(data.replace(arm, struct.pack("<II", 1, 2) + direct + retain + ret),
               "expected final managed MIR call", names, *options)
        reject(data.replace(retain, struct.pack("<BIIB", 52, dst + 1, dst, 0)),
               "expected MIR niche parameter", names, *options)

    predicate = struct.pack("<BIB4I", 8, 3, 0, 0, label("token_empty"), 1, 0)
    branch = struct.pack("<B3I", 1, 3, 2, 1)
    assert data.count(predicate + branch) == 1
    # A predicate helper cannot introduce a second word with an unknown
    # ownership protocol before the selector branches.
    pair = struct.pack("<BIB5I", 8, 3, 1, 4, 0, label("token_empty"), 1, 0)
    reject(data.replace(predicate + branch, pair + branch),
           "expected single managed MIR call result", names, *options)
    wrong = predicate[:-4] + struct.pack("<I", 2)
    reject(data.replace(predicate + branch, wrong + branch),
           "managed MIR call signature mismatch", names, *options)
    reject(data.replace(predicate + branch, predicate + struct.pack("<B3I", 1, 0, 2, 1)),
           "unsupported MIR type 4", names, *options)


def picked_checks(header, bodies, options):
    # Each call returns one owner in v3. A tag test may read only this word
    # and must release it exactly once before the branch.
    for name, pick, kind, count, token in [
        ("picked_empty", "pick_option", 4, 3, 7),
        ("picked_error", "pick_result", 5, 6, 13),
    ]:
        names = pick + "," + name
        data = header + struct.pack("<I", 2) + bodies[pick] + bodies[name]
        label, = struct.unpack_from("<I", bodies[pick], len(pick) + 8)
        call = struct.pack("<BIB6I", 8, 3, 0, 0, label, 3, 0, 1, 2)
        release = struct.pack("<BIIB", 53, token, 3, 0)
        start = struct.pack("<II", 0, count) + call
        assert data.count(start) == data.count(release) == 1
        wrong = struct.pack("<BIIB", 53, token, 1, 0)
        reject(data.replace(release, wrong), "wrong MIR niche release", names, *options)
        shorter = struct.pack("<II", 0, count - 1) + call
        reject(data.replace(start, shorter).replace(release, b""),
               "missing MIR niche release", names, *options)

        # Give the duplicate release a fresh Bool token so only the
        # ownership check can reject the second use of the tagged word.
        table = len(data) - len(bodies[name]) + 20 + 2 * len(name)
        size, = struct.unpack_from("<I", data, table)
        assert size == token + 1
        end = table + 4 + size
        extended = (data[:table] + struct.pack("<I", size + 1) +
                    data[table + 4:end] + b"\x02" + data[end:])
        longer = struct.pack("<II", 0, count + 1) + call
        duplicate = release + struct.pack("<BIIB", 53, size, 3, 0)
        reject(extended.replace(start, longer).replace(release, duplicate),
               f"unsupported MIR type {kind}", names, *options)

        # No early drop before the inspection, and no nested call while
        # the temporary would need a cleanup home on the failure path.
        reject(data.replace(start, longer + release), "wrong MIR niche release", names, *options)
        reject(data.replace(start, longer).replace(release, call + release),
               "missing MIR niche release", names, *options)

        if kind == 4:
            test = struct.pack("<BBII", 5, 1, 4, 3)
            wrong = struct.pack("<BBII", 5, 1, 4, 0)
            error = "invalid MIR option test"
        else:
            test = struct.pack("<BBBIII", 3, 5, 0, 5, 3, 4)
            wrong = struct.pack("<BBBIII", 3, 5, 0, 5, 0, 4)
            error = "invalid MIR result tag operation"
            mask = struct.pack("<BQI", 0, 1, 4)
            assert data.count(mask + test) == 1
            reject(data.replace(mask + test, struct.pack("<BQI", 0, 2, 4) + test),
                   error, names, *options)
        assert data.count(test) == 1
        reject(data.replace(test, wrong), error, names, *options)


def payload_checks(header, bodies, options):
    # v4 owns the tagged call result. The hit transfers its payload,
    # and the miss drops v4 before retaining fallback parameter v3.
    for name, callee, flag, payload, drop in [
        ("picked_value", "pick_option", 5, 6, 8),
        ("picked_failure", "pick_result", 8, 11, 13),
        ("picked_success", "pick_result", 8, 9, 11),
    ]:
        names = callee + "," + name
        prefix = header + struct.pack("<I", 2) + bodies[callee]
        body = bodies[name]

        def change(old, new, diagnostic):
            assert body.count(old) == 1
            reject(prefix + body.replace(old, new), diagnostic, names, *options)

        branch = struct.pack("<B3I", 1, flag, 1, 2)
        change(branch, struct.pack("<B3I", 1, flag, 2, 1), "unguarded MIR niche payload")
        change(branch, struct.pack("<B3I", 1, 2, 1, 2), "unguarded MIR niche payload")
        change(branch, struct.pack("<B3I", 1, flag, 0, 2), "invalid MIR niche branches")
        change(struct.pack("<BIIB", 53, drop, 4, 0), struct.pack("<BIIB", 53, drop, 0, 0),
               "wrong MIR niche release")
        change(struct.pack("<BIIB", 52, drop + 1, 3, 0),
               struct.pack("<BIIB", 52, drop + 1, payload, 0),
               "expected borrowed MIR reference argument")
        src = 10 if name == "picked_failure" else 4
        cast = struct.pack("<BBBII", 6, 2, 3, payload, src)
        change(cast, struct.pack("<BBBII", 6, 2, 3, payload, 1), "wrong MIR niche transfer")
        change(cast + struct.pack("<BBI", 2, 1, payload), cast + struct.pack("<BBI", 2, 1, 3),
               "wrong retained MIR return")
        change(cast + struct.pack("<BBI", 2, 1, payload), cast + struct.pack("<BI", 0, 0),
               "invalid MIR niche exit")
        if name == "picked_failure":
            change(struct.pack("<BQI", 0, 1, 9), struct.pack("<BQI", 0, 2, 9),
                   "wrong MIR niche transfer")
            change(struct.pack("<BBBIII", 3, 7, 5, 10, 4, 9),
                   struct.pack("<BBBIII", 3, 7, 5, 10, 0, 9), "wrong MIR niche transfer")


def child_checks():
    header, bodies = fixture_bodies("child")
    options = ["--coil-unwind", "panic", "--defer", "queue_cleanup"]

    def change(name, old, new, diagnostic):
        producer = "optional" if name == "maybe_child" else "pick"
        assert bodies[name].count(old) == 1
        data = header + struct.pack("<I", 2) + bodies[producer] + bodies[name].replace(old, new)
        reject(data, diagnostic, producer + "," + name, *options)

    # The retained field must belong to this temporary. Releasing it
    # before retaining the child could invalidate the last parent owner.
    for name, owner, source, field, token in [
        ("child", 3, 3, 4, 5), ("maybe_child", 4, 6, 7, 11),
    ]:
        load = struct.pack("<B3I", 11, field, source, 0)
        retain = struct.pack("<BIIB", 52, token, field, 0)
        drop = struct.pack("<BIIB", 53, token + 1, owner, 0)
        change(name, load, struct.pack("<B3I", 11, field, 0, 0), "wrong MIR niche field source")
        change(name, retain, struct.pack("<BIIB", 52, token, source, 0),
               "wrong MIR temporary field retain")
        change(name, drop, struct.pack("<BIIB", 53, token + 1, field, 0),
               "wrong MIR niche release")
        change(name, retain + drop, drop + retain, "unexpected MIR tag")
        change(name, drop + struct.pack("<BBI", 2, 1, field),
               drop + struct.pack("<BBI", 2, 1, source), "wrong retained MIR return")
    change("value", struct.pack("<B3I", 11, 5, 4, 0), struct.pack("<B3I", 11, 5, 3, 0),
           "wrong MIR niche field source")
    change("value", struct.pack("<BIIB", 53, 7, 3, 0), struct.pack("<BIIB", 53, 7, 4, 0),
           "wrong MIR niche release")
    change("maybe_child", struct.pack("<B3I", 1, 5, 1, 2), struct.pack("<B3I", 1, 5, 2, 1),
           "unguarded MIR niche payload")

    path = Path("target/child.cnmir")
    path.write_bytes(header + struct.pack("<I", len(bodies)) + b"".join(bodies.values()))
    source = Path("adapters/fixtures/child.coil").read_bytes()
    for arch in ("x86_64", "aarch64", "riscv64"):
        for suffix, flags in (("", []), ("-opt", ["--optimize"])):
            run = subprocess.run(["target/test-section", arch, ",".join(bodies), path, *options,
                                  *flags], capture_output=True, check=True)
            rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
            assert [source[r[4]:r[5]].strip() for r in rows] == [
                b"pick(a, b, first)", b"return pick(a, b, first).leaf",
                b"pick(a, b, first)", b"return pick(a, b, first).leaf.x",
                b"return pick(a, b, first).leaf.x", b"optional(a, b, first)", b"return t.leaf",
                b"outcome(a, b, first)", b"return t.leaf",
                b"outcome(a, b, first)", b"return t.leaf"]
            Path(f"target/{arch}-child{suffix}.o").write_bytes(run.stdout)

    archive = Path("target/child.ccoil").read_bytes()
    pick, consume = "optional$own", "maybe_child$own"
    selector = niche_owned_body(archive, pick)
    # This entry ends in two absent pair indices, for the cleanup pad
    # and then the enclosing function.
    caller = niche_owned_body(archive, consume, pad=True)
    prefix = header + struct.pack("<I", 2)
    owned = {pick: selector, consume: caller}

    def mutate(fmt, old, new, diagnostic, producer=pick, consumer=consume):
        original = struct.pack(fmt, *old)
        body = owned[consumer]
        assert body.count(original) == 1
        changed = body.replace(original, struct.pack(fmt, *new))
        reject(prefix + owned[producer] + changed, diagnostic, producer + "," + consumer, *options)

    # Each parent argument must transfer exactly once. Keep the fallback
    # in its home across the call and clear it before the field read.
    target, = struct.unpack_from("<I", selector, len(pick) + 8)
    call = (8, 4, 0, 0, target, 3, 0, 1, 2)
    mutate("<BIB6I", call, (*call[:-2], 0, 2), "wrong MIR consuming selector argument")
    for slot, token in enumerate((10, 12, 24)):
        mutate("<B3I", (34, token, slot, token - 1), (34, token, (slot + 1) % 3, token - 1),
               "unexpected MIR cleanup word")
    for token, value in ((13, 4), (14, 3), (16, 4)):
        mutate("<BIIB", (53, token, value, 0), (53, token, 0, 0), "wrong MIR niche release")
    mutate("<BIIB", (52, 15, 7, 0), (52, 15, 3, 0), "wrong MIR temporary field retain")
    mutate("<B3I", (1, 5, 1, 2), (1, 5, 2, 1), "unguarded MIR niche payload")
    for value in (3, 7):
        mutate("<BBIBI", (2, 1, value, 0, 0), (2, 1, 6, 0, 0),
               "wrong MIR consuming selector return")

    # Borrowed and consuming selectors have identical native signatures.
    borrowed = bodies["optional"]
    label, = struct.unpack_from("<I", borrowed, len("optional") + 8)
    wrong = caller.replace(struct.pack("<BIB6I", *call),
                           struct.pack("<BIB6I", *call[:4], label, *call[5:]))
    for order, section in (("optional," + consume, borrowed + wrong),
                           (consume + ",optional", wrong + borrowed)):
        reject(prefix + section, "managed MIR call signature mismatch", order, *options)

    # Resolve the caller first. Even a consuming entry must return the
    # expected niche encoding before its body can be interpreted.
    signature = struct.pack("<4IBBI", 3, 0, 1, 2, 4, 255, 0)
    assert selector.count(signature) == 1
    wrong = selector.replace(signature, struct.pack("<4IBBI", 3, 0, 1, 2, 5, 255, 0))
    reject(prefix + caller + wrong, "managed MIR call signature mismatch",
           consume + "," + pick, *options)

    # The Err field address uses the untagged parent, but the release
    # and unwind paths must keep the original encoded result.
    result_pick = "outcome$own"
    owned[result_pick] = niche_owned_body(archive, result_pick)
    for name, token in (("success_child$own", 19), ("error_child$own", 21)):
        owned[name] = niche_owned_body(archive, name, pad=True)
        pair = (result_pick, name)
        mutate("<B3I", (1, 8, 1, 2), (1, 8, 2, 1), "unguarded MIR niche payload", *pair)
        mutate("<BQI", (0, 1, 5), (0, 2, 5), "invalid MIR result tag operation", *pair)
        mutate("<BIIB", (53, token, 4, 0), (53, token, 3, 0), "wrong MIR niche release", *pair)
        if name == "error_child$own":
            mutate("<BQI", (0, 1, 9), (0, 2, 9), "wrong MIR niche transfer", *pair)
            mutate("<BIIB", (53, token, 4, 0), (53, token, 10, 0), "wrong MIR niche release", *pair)

    names = ",".join(owned)
    data = header + struct.pack("<I", len(owned)) + b"".join(owned.values())
    path = Path("target/owned_child.cnmir")
    path.write_bytes(data)
    for arch in ("x86_64", "aarch64", "riscv64"):
        for suffix, flags in (("", []), ("-opt", ["--optimize"])):
            run = subprocess.run(["target/test-section", arch, names, path, *options, *flags],
                                 capture_output=True, check=True)
            rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
            assert [source[r[4]:r[5]].strip() for r in rows] == [
                b"optional(a, b, first)", b"return t.leaf",
                b"outcome(a, b, first)", b"return t.leaf",
                b"outcome(a, b, first)", b"return t.leaf"]
            Path(f"target/{arch}-owned_child{suffix}.o").write_bytes(run.stdout)


def tag_field_checks(header, bodies):
    # The field load needs the original owner on its failure edge. A
    # failed producer instead queues an empty slot.
    options = ["--coil-unwind", "panic", "--defer", "queue_cleanup"]
    readers = ["picked_x", "failure_x", "success_x"]
    for name, producer, flag, cast, drop, miss in [
        ("picked_x", "pick_option", 4, 5, 9, 8),
        ("failure_x", "pick_result", 7, 10, 14, 13),
        ("success_x", "pick_result", 7, 8, 12, 11),
    ]:
        body = bodies[name]
        prefix = header + struct.pack("<I", 2) + bodies[producer]
        names = producer + "," + name
        for mode in (["--coil-rc"], options[:2]):
            reject(prefix + body, "missing MIR niche release", names, *mode)

        def change(old, new, diagnostic):
            assert body.count(old) == 1
            reject(prefix + body.replace(old, new), diagnostic, names, *options)

        branch = struct.pack("<B3I", 1, flag, 1, 2)
        change(branch, struct.pack("<B3I", 1, flag, 2, 1), "unguarded MIR niche payload")
        load = struct.pack("<B3I", 11, cast + 1, cast, 0)
        change(load, struct.pack("<B3I", 11, cast + 1, 3, 0), "wrong MIR niche field source")
        release = struct.pack("<BIIB", 53, drop, 3, 0)
        change(release, struct.pack("<BIIB", 53, drop, cast, 0), "wrong MIR niche release")
        change(struct.pack("<BIIB", 53, miss, 3, 0), struct.pack("<BIIB", 53, miss, 1, 0),
               "wrong MIR niche release")
        change(load + release, release + load, "unexpected MIR tag")
        change(release + struct.pack("<BBI", 2, 1, cast + 1),
               release + struct.pack("<BBI", 2, 1, miss - 1), "wrong MIR niche field return")

    group = readers + ["pick_option", "pick_result"]
    path = Path("target/tag_fields.cnmir")
    path.write_bytes(header + struct.pack("<I", len(group)) + b"".join(bodies[n] for n in group))
    source = Path("adapters/fixtures/forward.coil").read_bytes()
    for arch in ("x86_64", "aarch64", "riscv64"):
        for suffix, flags in (("", []), ("-opt", ["--optimize"])):
            run = subprocess.run(["target/test-section", arch, ",".join(group), path, *options,
                                  *flags], capture_output=True, check=True)
            rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
            assert [source[r[4]:r[5]].strip() for r in rows] == [
                b"pick_option(a, b, first)", b"return t.x", b"pick_result(a, b, first)", b"return t.x",
                b"pick_result(a, b, first)", b"return t.x"]
            Path(f"target/{arch}-tag_fields{suffix}.o").write_bytes(run.stdout)
    for name in readers:
        del bodies[name]


def owning_transfer_checks(header, archive):
    options = ["--coil-unwind", "panic", "--defer", "queue_cleanup"]
    producers = ["pick_option$own", "pick_result$own"]
    bodies = {name: niche_owned_body(archive, name) for name in producers}
    for name, producer, flag, payload, drop, miss in [
        ("picked_value$own", producers[0], 5, 6, 13, 12),
        ("picked_failure$own", producers[1], 8, 11, 17, 18),
        ("picked_success$own", producers[1], 8, 9, 16, 15),
    ]:
        body = bodies[name] = niche_owned_body(archive, name, pad=True)
        prefix = header + struct.pack("<I", 2) + bodies[producer]

        def change(fmt, old, new, diagnostic):
            original = struct.pack(fmt, *old)
            assert body.count(original) == 1
            reject(prefix + body.replace(original, struct.pack(fmt, *new)),
                   diagnostic, producer + "," + name, *options)

        # The match drops only the fallback, the miss only the tagged
        # result. Neither arm may return a released input or retain twice.
        change("<B3I", (1, flag, 1, 2), (1, flag, 2, 1), "unguarded MIR niche payload")
        for token, owner, other in [(drop, 3, 4), (miss, 4, 3)]:
            change("<BIIB", (53, token, owner, 0), (53, token, other, 0),
                   "wrong MIR niche release")
        for value, wrong in [(payload, 3), (3, payload)]:
            change("<BBIBI", (2, 1, value, 0, 0), (2, 1, wrong, 0, 0),
                   "wrong MIR consuming selector return")
        if name == "picked_value$own":
            # A second miss would discard the payload even on Some.
            # Use a distinct token to keep the duplicate arm valid SSA.
            clear = struct.pack("<BQI", 0, 0, 20) + struct.pack("<B3I", 34, 21, 2, 20)
            cast = struct.pack("<3BII", 6, 2, 3, payload, 4)
            hit = struct.pack("<II", 2, 4) + clear + struct.pack("<BIIB", 53, drop, 3, 0)
            hit += cast + struct.pack("<BBIBI", 2, 1, payload, 0, 0)
            replacement = struct.pack("<II", 2, 1) + struct.pack("<BIIB", 53, drop, 4, 0)
            replacement += struct.pack("<BBIBI", 2, 1, 3, 0, 0)
            assert body.count(hit) == 1
            reject(prefix + body.replace(hit, replacement), "missing MIR consuming selector match",
                   producer + "," + name, *options)
        if name == "picked_failure$own":
            change("<BQI", (0, 1, 9), (0, 0, 9), "wrong MIR niche transfer")
            change("<3BII", (6, 2, 3, 11, 10), (6, 2, 3, 11, 4), "wrong MIR niche transfer")

    path = Path("target/owned_forward.cnmir")
    path.write_bytes(header + struct.pack("<I", len(bodies)) + b"".join(bodies.values()))
    source = Path("adapters/fixtures/forward.coil").read_bytes()
    for arch in ("x86_64", "aarch64", "riscv64"):
        for suffix, flags in (("", []), ("-opt", ["--optimize"])):
            run = subprocess.run(["target/test-section", arch, ",".join(bodies), path, *options,
                                  *flags], capture_output=True, check=True)
            rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
            assert [source[r[4]:r[5]].strip() for r in rows] == [
                b"pick_option(a, b, first)", b"pick_result(a, b, first)", b"pick_result(a, b, first)"]
            Path(f"target/{arch}-owned_forward{suffix}.o").write_bytes(run.stdout)


def forward_checks():
    header, bodies = fixture_bodies("forward")
    tag_field_checks(header, bodies)
    archive = Path("target/forward.ccoil").read_bytes()
    owning_transfer_checks(header, archive)
    prefix = header + struct.pack("<I", 1)
    for name, kind, opposite in [("pick_option", 4, 5), ("pick_result", 5, 4)]:
        own = name + "$own"
        bodies[own] = niche_owned_body(archive, own)
        # Block 1 returns v1. Borrowed bodies retain it, consuming bodies
        # drop v0. Neither may substitute a non-parameter or a different
        # tag encoding even though all these words are the same width.
        types = struct.pack("<I7B", 7, kind, kind, 2, kind, kind, 2, 2)
        ret = struct.pack("<BBIBI", 2, 1, 1, 0, 0)
        for symbol, op, token, arg in [(name, 52, 5, 1), (own, 53, 6, 0)]:
            data = prefix + bodies[symbol]
            action = struct.pack("<IIBIIB", 1, 1, op, token, arg, 0)
            assert data.count(action + ret) == data.count(action) == data.count(types) == 1
            for other in (3, opposite):
                wrong = struct.pack("<I7B", 7, kind, other, 2, kind, kind, 2, 2)
                reject(data.replace(types, wrong), "expected MIR niche parameter",
                       symbol, "--coil-rc")
            forged = struct.pack("<IIBIIB", 1, 1, op, token, 3 if symbol == name else 0, 0)
            forged += struct.pack("<BBIBI", 2, 1, 3, 0, 0)
            reject(data.replace(action + ret, forged), "expected MIR niche parameter",
                   symbol, "--coil-rc")
            missing = "unreleased MIR parameter" if symbol == own else "expected exactly one retain"
            reject(data.replace(action, struct.pack("<II", 1, 0)), missing, symbol, "--coil-rc")
            wrong = struct.pack("<IIBIIB", 1, 1, op, token, 1 - arg, 0)
            error = "already consumed" if symbol == own else "wrong retained MIR return"
            reject(data.replace(action, wrong), error, symbol, "--coil-rc")
            reject(data.replace(action, action[:-1] + b"\x01"), "unexpected MIR tag",
                   symbol, "--coil-rc")
            doubled = struct.pack("<II", 1, 2) + action[8:] * 2
            error = "already consumed" if symbol == own else "unsupported MIR niche producer"
            reject(data.replace(action, doubled), error, symbol, "--coil-rc")

    options = ["--coil-unwind", "relay_bail"]
    relay_checks(header, bodies, options)
    picked_checks(header, bodies, ["--coil-rc"])
    picked_checks(header, bodies, options)
    payload_checks(header, bodies, options)
    # A wrapper has no live cleanup words and needs no deferred-release
    # hook. Scalar-only calls also need no runtime retain or release.
    scalar = Path("target/forward-scalar.cnmir")
    scalar.write_bytes(header + struct.pack("<I", 2) + bodies["relay_empty"] + bodies["token_empty"])
    obj = Path("target/forward-scalar.o")
    obj.write_bytes(subprocess.check_output(["target/test-section", "x86_64",
                                            "relay_empty,token_empty", scalar, "--coil-rc"]))
    assert b"coil_native_rc" not in subprocess.check_output(["nm", "-u", obj])
    source = Path("adapters/fixtures/forward.coil").read_bytes()
    path = Path("target/forward.cnmir")
    path.write_bytes(header + struct.pack("<I", len(bodies)) + b"".join(bodies.values()))
    for arch in ("x86_64", "aarch64", "riscv64"):
        command = ["target/test-section", arch, ",".join(bodies), path]
        subprocess.check_output(command + ["--coil-rc"])
        for suffix, flags in (("", []), ("-opt", ["--optimize"])):
            run = subprocess.run(command + options + flags, capture_output=True, check=True)
            rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
            assert [source[r[4]:r[5]].rstrip() for r in rows] == [
                b"pick_option(a, b, first)", b"pick_result(a, b, first)", b"token_empty(item)",
                b"token_empty(a)", b"relay_option(a, b, first)", b"relay_result(a, b, first)",
                b"pick_option(a, b, first)", b"pick_result(a, b, first)",
                b"pick_option(a, b, first)", b"pick_result(a, b, first)", b"pick_result(a, b, first)"]
            Path(f"target/{arch}-forward{suffix}.o").write_bytes(run.stdout)
            # Other functions in the group may request a cleanup queue.
            # These selectors must still take the same checked call path.
            queued = subprocess.run(command + options + ["--defer", "queue"] + flags,
                                    capture_output=True, check=True)
            assert queued.stderr == run.stderr
            assert queued.stdout == run.stdout


def niche_checks():
    header, bodies = fixture_bodies("construct")
    prefix = header + struct.pack("<I", 1)

    delayed = {}

    def accept(name, body):
        path = Path("target/niche-delayed.cnmir")
        path.write_bytes(prefix + body)
        assert subprocess.check_output(["target/test-section", "x86_64", name, path, "--coil-rc"])

    def jump(label, dest):
        return struct.pack("<IIBI", label, 0, 0, dest)

    # A cast is only valid on the matching path, including every incoming edge.
    for name, flag in [("optional_x", 1), ("optional_value", 2),
                       ("result_x", 4), ("result_error", 5)]:
        data = prefix + bodies[name]
        branch = struct.pack("<B3I", 1, flag, 1, 2)
        assert data.count(branch) == 1
        reject(data.replace(branch, struct.pack("<B3I", 1, flag, 2, 1)),
               "unguarded MIR niche payload", name, "--coil-rc")
        target = 1 if name == "result_error" else 2
        reject(data.replace(branch, struct.pack("<B3I", 1, flag, target, target)),
               "unguarded MIR niche payload", name, "--coil-rc")

        # Route only the matching edge through two empty blocks. Serialize
        # them before and after the cast, preserving the fixture's metadata.
        body = bodies[name]
        split = body.index(branch)
        start = body.rindex(struct.pack("<III", 3, 0, 1 if flag < 4 else 4), 0, split)
        last = {"optional_x": 3, "optional_value": 3, "result_x": 6, "result_error": 1}[name]
        ret = struct.pack("<BBIBI", 2, 1, last, 0, 0)
        end = body.index(ret, split + len(branch)) + len(ret)
        arms = body[split + len(branch):end]
        head = body[:start] + struct.pack("<I", 5) + body[start + 4:split]
        taken, other = (3, 2) if target == 1 else (1, 3)
        guard = struct.pack("<B3I", 1, flag, taken, other)
        links = jump(3, 4) + jump(4, target)
        accept(name, head + guard + links + arms + body[end:])
        delayed[name] = head + guard + arms + jump(4, target) + jump(3, 4) + body[end:]
        accept(name, delayed[name])
        wrong = struct.pack("<B3I", 1, flag, other, taken)
        reject(prefix + head + wrong + arms + links + body[end:],
               "unguarded MIR niche payload", name, "--coil-rc")

        if name == "optional_x":
            # An unrelated Bool v5 chooses between two independent tests of
            # the same Option, neither of which dominates the payload cast.
            signature = struct.pack("<I5BII", 5, 4, 2, 3, 0, 0, 1, 0)
            extended = struct.pack("<I7BIII", 7, 4, 2, 3, 0, 0, 2, 2, 2, 0, 5)
            assert body[:start].count(signature) == 1
            diamond = body[:start].replace(signature, extended)
            diamond += struct.pack("<IIIB3I", 7, 0, 0, 1, 5, 3, 4)
            left = struct.pack("<II", 3, 1) + body[start + 12:split]
            left += struct.pack("<B3I", 1, 1, 1, 5)
            right = struct.pack("<IIBBIIB3I", 4, 1, 5, 1, 6, 0, 1, 6, 1, 6)
            join = diamond + arms + jump(5, 2) + jump(6, 2) + left
            delayed[name] = join + right + body[end:]
            accept(name, delayed[name])
            # One successful proof cannot excuse the unguarded second path.
            reject(prefix + join + jump(4, 6) + body[end:],
                   "unguarded MIR niche payload", name, "--coil-rc")

    # Exercise both paths through the diamond and exact reference transfers.
    path = Path("target/niche-group.cnmir")
    path.write_bytes(header + struct.pack("<I", len(delayed)) + b"".join(delayed.values()))
    for arch in ("x86_64", "aarch64", "riscv64"):
        for suffix, flags in (("", []), ("-opt", ["--optimize"])):
            obj = subprocess.check_output(["target/test-section", arch, ",".join(delayed),
                                           path, "--coil-rc", *flags])
            Path(f"target/{arch}-niche{suffix}.o").write_bytes(obj)

    for name, id_ in [("result_x", 1), ("result_error", 6)]:
        data = prefix + bodies[name]
        bit = struct.pack("<BQI", 0, 1, id_)
        assert data.count(bit) == 1
        reject(data.replace(bit, struct.pack("<BQI", 0, 2, id_)),
               "invalid MIR result tag operation", name, "--coil-rc")

    data = prefix + bodies["maybe_sample"]
    zero = struct.pack("<BQI", 0, 0, 4)
    retain = struct.pack("<BIIB", 52, 7, 3, 0)
    for old, new, error in [
        (zero, struct.pack("<BQI", 0, 42, 4), "zero MIR option result"),
        (retain, struct.pack("<BIIB", 52, 7, 0, 0), "unexpected MIR cleanup word"),
        (retain, struct.pack("<BIIB", 53, 7, 3, 0), "unexpected MIR tag"),
    ]:
        assert data.count(old) == 1
        reject(data.replace(old, new), error, "maybe_sample", "--coil-rc")

    data = prefix + bodies["outcome"]
    bit = struct.pack("<BQI", 0, 1, 6)
    tagged = struct.pack("<BBBIII", 3, 6, 5, 7, 1, 6)
    retain = struct.pack("<BIIB", 52, 8, 7, 0)
    for old, new, error in [
        (bit, struct.pack("<BQI", 0, 2, 6), "invalid MIR error result tag"),
        (tagged, struct.pack("<BBBIII", 3, 6, 5, 7, 6, 6), "borrowed MIR reference"),
        (tagged, struct.pack("<BBBIII", 3, 7, 5, 7, 1, 6), "unexpected MIR tag"),
        (retain, struct.pack("<BIIB", 52, 8, 1, 0), "unexpected MIR cleanup word"),
    ]:
        assert data.count(old) == 1
        reject(data.replace(old, new), error, "outcome", "--coil-rc")

    archive = Path("target/construct.ccoil").read_bytes()
    def consuming(name):
        data = prefix + niche_owned_body(archive, name)
        path = Path("target/niche-owned.cnmir")
        path.write_bytes(data)
        subprocess.check_output(["target/test-section", "x86_64", name, path, "--coil-rc"])
        return data

    for name, token, result in [("optional_value$own", 6, 3), ("result_error$own", 10, 8)]:
        data = consuming(name)
        release = struct.pack("<BIIB", 53, token, 1, 0)
        ret = struct.pack("<BBIBI", 2, 1, result, 0, 0)
        assert data.count(release) == data.count(ret) == 1
        reject(data.replace(release, struct.pack("<BIIB", 53, token, 0, 0)),
               "already consumed", name, "--coil-rc")
        reject(data.replace(ret, struct.pack("<BBIBI", 2, 1, 1, 0, 0)),
               "already consumed", name, "--coil-rc")
        reject(data.replace(ret, struct.pack("<BBIBI", 2, 1, 0, 0, 0)),
               "unwrapped MIR owner return", name, "--coil-rc")

    for name, label in [("maybe_sample$own", 1), ("status$own", 2)]:
        data = consuming(name)
        empty = struct.pack("<IIBIIB", label, 3, 53, 6, 0, 0)
        assert data.count(empty) == 1
        reject(data.replace(empty, struct.pack("<II", label, 2)),
               "unreleased MIR parameter", name, "--coil-rc")

    name = "outcome$own"
    data = consuming(name)
    release = struct.pack("<BIIB", 53, 9, 0, 0)
    ret = struct.pack("<BBIBI", 2, 1, 7, 0, 0)
    assert data.count(release) == data.count(ret) == 1
    reject(data.replace(release, struct.pack("<BIIB", 53, 9, 1, 0)),
           "already consumed", name, "--coil-rc")
    reject(data.replace(ret, struct.pack("<BBIBI", 2, 1, 1, 0, 0)),
           "wrong MIR niche transfer result", name, "--coil-rc")


def product_mutations():
    header, bodies = fixture_bodies("products")
    data = header + struct.pack("<I", 1) + bodies["extend"]
    cow = struct.pack("<BIIBI", 14, 2, 0, 1, 1)
    push = struct.pack("<BIII", 17, 5, 4, 1)
    assert data.count(cow) == data.count(push) == 1
    for original, replacement, message in [
        (cow, cow[:-4] + bytes([255]) * 4, "expected MIR unique field slot"),
        (cow, struct.pack("<BIIBI", 14, 2, 0, 0, 1), "non-unique sharing"),
        (push, struct.pack("<BIII", 17, 1, 4, 1), "expected MIR mutation handle"),
        (push, struct.pack("<BIII", 60, 5, 4, 0), "unsupported MIR type"),
        (push, struct.pack("<BIII", 17, 5, 4, 4), "expected borrowed MIR reference argument"),
        (push, struct.pack("<BIII", 17, 5, 0, 1), "expected immediately borrowed"),
    ]:
        reject(data.replace(original, replacement), message, "extend", "--coil-rc")
    # The helper and its paired marker must agree. Changing the slot
    # or detaching the field again invalidates the cross-block store.
    data = header + struct.pack("<I", 1) + bodies["fill"]
    barrier = struct.pack("<BII", 15, 7, 6)
    field = struct.pack("<BIII", 11, 8, 0, 1)
    assert data.count(barrier) == data.count(field) == 1
    for original, replacement, message in [
        (barrier, struct.pack("<BII", 15, 7, 0), "invalid MIR mutation safepoint"),
        (barrier, struct.pack("<BII", 15, 1, 6), "invalid MIR mutation safepoint"),
        (barrier, struct.pack("<BIIBI", 14, 7, 0, 1, 1), "unstable MIR vector field borrow"),
        (field, struct.pack("<BIII", 11, 8, 0, 2), "expected borrowed MIR heap parameter"),
    ]:
        reject(data.replace(original, replacement), message, "fill", "--coil-rc")
    data = header + struct.pack("<I", 1) + bodies["set_x"]
    store = struct.pack("<BIIII", 54, 3, 0, 1, 0)
    assert data.count(store) == 1
    for replacement, message in [
        (bytes([13]) + store[1:], "expected MIR mutation handle"),
        (bytes([62]) + store[1:], "unsupported managed MIR instruction"),
        (struct.pack("<BIIII", 54, 3, 1, 1, 0), "expected borrowed MIR heap parameter"),
        (struct.pack("<BIIII", 54, 3, 0, 0, 0), "unsupported MIR type"),
    ]:
        reject(data.replace(store, replacement), message, "set_x", "--coil-rc")
    data = header + struct.pack("<I", 1) + bodies["set_origin"]
    ref = struct.pack("<BIIII", 13, 2, 0, 1, 0)
    assert data.count(ref) == 1
    for replacement, message in [
        (bytes([62]) + ref[1:], "unsupported managed MIR instruction"),
        (struct.pack("<BIIII", 13, 2, 0, 2, 0), "expected borrowed MIR reference argument"),
        (struct.pack("<BIIII", 13, 2, 0, 3, 0), "expected borrowed MIR reference argument"),
    ]:
        reject(data.replace(ref, replacement), message, "set_origin", "--coil-rc")
    reject(data, "invalid MIR unwind symbol", "set_origin", "--coil-unwind", "coil_native_set_field")
    data = header + struct.pack("<I", 1) + bodies["append_point"]
    detach = struct.pack("<BIII", 58, 3, 0, 1)
    assert data.count(detach) == 1
    reject(data.replace(detach, struct.pack("<BIII", 58, 3, 0, 2)),
           "unsupported MIR type", "append_point", "--coil-rc")


def nested_writes():
    header, bodies = fixture_bodies("nested")
    name, owned = owned_section("nested", "replace")
    assert owned.startswith(header + struct.pack("<I", 1))
    path = Path("target/nested.cnmir")
    path.write_bytes(header + struct.pack("<I", 2) + bodies["replace"] + owned[len(header)+4:])
    opts = ["--coil-unwind", "report_panic", "--defer", "queue_cleanup"]
    source = Path("adapters/fixtures/nested.coil").read_bytes()
    for arch in ("x86_64", "aarch64", "riscv64"):
        run = subprocess.run(["target/test-section", arch, "replace," + name, path, *opts],
                             capture_output=True)
        assert run.returncode == 0, run.stderr
        Path(f"target/{arch}-nested.o").write_bytes(run.stdout)
        rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
        assert [(r[1], source[r[4]:r[5]]) for r in rows] == [(0, b"xs[i] = v"), (1, b"xs[i] = v")]
    single = header + struct.pack("<I", 1) + bodies["replace"]
    reject(single, "unsupported managed MIR instruction", "replace", *opts[:2])
    store = struct.pack("<BIIIIB", 61, 5, 0, 1, 4, 0)
    assert single.count(store) == 1
    for invalid in [struct.pack("<BIIIIB", 61, 5, 0, 1, 2, 0),
                    struct.pack("<BIIIIB", 61, 5, 2, 1, 4, 0)]:
        reject(single.replace(store, invalid), "unexpected MIR cleanup word", "replace", *opts)
    release = struct.pack("<BIIB", 53, 10, 2, 0)
    assert owned.count(release) == 1
    reject(owned.replace(release, struct.pack("<BIIB", 53, 10, 3, 0)),
           "unexpected MIR cleanup word", name, *opts)


def owned_writes():
    name, section = owned_section("owned_write", "assign")
    path = Path("target/owned-write.cnmir")
    path.write_bytes(section)
    source = Path("testing/owned_write.coil").read_bytes()
    opts = ["--coil-unwind", "report_panic", "--defer", "queue_cleanup"]
    for arch in ("x86_64", "aarch64", "riscv64"):
        run = subprocess.run(["target/test-section", arch, name, path, *opts], capture_output=True)
        assert run.returncode == 0, run.stderr
        Path(f"target/{arch}-owned-write.o").write_bytes(run.stdout)
        rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
        assert [source[r[4]:r[5]].strip() for r in rows] == [b"left[0]", b"right[i] = true", b"right[i]"]
    reject(section, "unsupported owning MIR instruction", name, *opts[:2])
    store = struct.pack("<BIIIIB", 55, 10, 1, 2, 7, 0)
    assert section.count(store) == 1
    released = struct.pack("<BIIIIB", 55, 10, 0, 2, 7, 0)
    reject(section.replace(store, released), "MIR parameter already consumed", name, *opts)
    reject(section.replace(store, bytes([61]) + store[1:]),
           "unsupported owning MIR instruction", name, *opts)


def owned_reads():
    name, section = owned_section("owned_bounds", "pick")
    path = Path("target/owned-read.cnmir")
    path.write_bytes(section)
    opts = ["--coil-unwind", "report_panic", "--defer", "queue_cleanup"]
    for arch in ("x86_64", "aarch64", "riscv64"):
        run = subprocess.run(["target/test-section", arch, name, path, *opts],
                             capture_output=True, check=True)
        Path(f"target/{arch}-owned-read.o").write_bytes(run.stdout)
        assert len(run.stderr.splitlines()) == 2
    reject(section, "unsupported owning MIR instruction", name, *opts[:2])
    reject(section, "conflicting MIR cleanup hooks", name, *opts[:3], "report_panic")
    clear = struct.pack("<BIII", 34, 28, 0, 27)
    release = struct.pack("<BIIB", 53, 13, 0, 0)
    load = struct.pack("<BII", 33, 4, 1)
    second = struct.pack("<BIIIB", 9, 9, 1, 2, 0)
    for old, new, error in [
        (clear, struct.pack("<BIII", 34, 28, 0, 5), "invalid MIR owner clear"),
        (release, struct.pack("<BIIB", 53, 13, 1, 0), "wrong MIR owner release"),
        (load, struct.pack("<BII", 33, 4, 0), "unexpected MIR cleanup word"),
        (second, struct.pack("<BIIIB", 9, 9, 0, 2, 0), "MIR parameter already consumed"),
    ]:
        assert section.count(old) == 1
        reject(section.replace(old, new), error, name, *opts)


def extrema():
    header, bodies = fixture_bodies("extrema")
    names = ",".join(bodies)
    source = Path("adapters/fixtures/extrema.coil").read_bytes()
    path = Path("target/extrema.cnmir")
    path.write_bytes(header + struct.pack("<I", len(bodies)) + b"".join(bodies.values()))
    expected = None
    for arch in ("x86_64", "aarch64", "riscv64"):
        for suffix, flags in (("", []), ("-opt", ["--optimize", "--unwind-tables"])):
            run = subprocess.run(["target/test-section", arch, names, path,
                                  "--coil-unwind", "report_panic", *flags],
                                 capture_output=True, check=True)
            if expected is None:
                rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
                assert [source[r[4]:r[5]].strip() for r in rows] == [b"xs[i]", b"i += 1"] * len(bodies)
                expected = run.stderr
            assert run.stderr == expected
            Path(f"target/{arch}-extrema{suffix}.o").write_bytes(run.stdout)

    # Prove these fixtures actually exercise all comparison folds. Reject
    # adjacent reserved encodings before interpreting the lane expression.
    for name, body in bodies.items():
        lane = 1 if name.endswith("_int") else 3
        fold = {"min_first": 8, "min_last": 9, "max_first": 10, "max_last": 11}[name.rsplit("_", 1)[0]]
        term = bytes([4, 81, 2]) if name.endswith("_single") else bytes([2])
        marker = bytes([lane, fold]) + term + struct.pack("<I", 0)
        assert body.count(marker) == 1, name
        if fold == 8:
            for bad in (7, 12, 255):
                malformed = body.replace(marker, bytes([lane, bad]) + marker[2:])
                reject(header + struct.pack("<I", 1) + malformed, "unsupported MIR reduction", name, "--coil-rc")


def check_mapped_fixture(fixture, expected):
    header, bodies = fixture_bodies(fixture)
    options = ["--coil-unwind", "report_panic"]
    source = Path(f"adapters/fixtures/{fixture}.coil").read_bytes()
    path = Path(f"target/{fixture}.cnmir")
    path.write_bytes(header + struct.pack("<I", len(bodies)) + b"".join(bodies.values()))
    for arch in ("x86_64", "aarch64", "riscv64"):
        for suffix, flags in (("", []), ("-opt", ["--optimize", "--unwind-tables"])):
            run = subprocess.run(["target/test-section", arch, ",".join(bodies), path,
                                  *options, *flags], capture_output=True, check=True)
            rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
            assert [source[r[4]:r[5]].strip() for r in rows] == expected
            obj = Path(f"target/{arch}-{fixture}{suffix}.o")
            obj.write_bytes(run.stdout)
            undefined = subprocess.check_output(["nm", "-u", obj])
            assert b"!mapped" not in undefined
            assert b"coil_native_view" in undefined
            if fixture in ("store_loops", "store_ranges", "mixed_stores", "four_inputs", "select_stores"):
                assert b"coil_native_store_index" in undefined

    return header, bodies, options


def mapped_reductions():
    header, bodies, options = check_mapped_fixture("select_stores", [
        b"a[i]", b"out[i] = x", b"out[i] = fallback", b"i += 1"] * 2 + [
        b"a[i]", b"out[i] = x", b"i += 1"])
    # The mask and true arm share an input. Check both load tags even
    # when the repeated descriptor can reuse the first view.
    load = struct.pack("<BIIB", 2, 1, 38, 1)
    threshold = struct.pack("<BIB", 0, 3, 1)
    fallback = struct.pack("<BIB", 0, 4, 1)
    term = bytes([5, 3, 66]) + load + threshold + load + fallback
    body = bodies["select_int"]
    assert body.count(term) == 1
    for index in (2 + len(load), 2 + 2 * len(load) + len(threshold), len(term) - 1):
        bad = bytearray(term)
        bad[index] = 3
        reject(header + struct.pack("<I", 1) + body.replace(term, bad),
               "unexpected MIR tag", "select_int", *options)
    header, bodies, options = check_mapped_fixture("mapped_extrema", [
        b"xs[i]", b"xs[i] + bias", b"i += 1", b"xs[i]", b"i += 1",
        b"a[i]", b"b[i]", b"i += 1"])
    marker = bytes([3, 11, 3, 12, 2])
    body = bodies["max_scaled"]
    assert body.count(marker) == 1
    for fold in (7, 12):
        bad = body.replace(marker, bytes([3, fold]) + marker[2:])
        reject(header + struct.pack("<I", 1) + bad,
               "unsupported MIR reduction", "max_scaled", *options)
    check_mapped_fixture("lane_ops", [
        b"xs[i]", b"i += 1", b"xs[i]", b"-xs[i]", b"acc += -xs[i]", b"i += 1",
        b"xs[i]", b"i += 1", b"xs[i]", b"acc += xs[i] as int", b"i += 1", b"xs[i]", b"i += 1"])
    check_mapped_fixture("store_ranges", [
        b"xs[i + 2]", b"out[i] = xs[i + 2] + bias", b"", b"i + 2", b"xs[i + 2] + bias",
        b"i += 1", b"a[i]", b"b[i]", b"out[i] = a[i] - b[i]", b"a[i] - b[i]", b"i += 1",
        b"a[i]", b"b[i]", b"out[i] = x - y", b"x - y", b"x + y", b"total += x + y", b"i += 1",
        b"a[i]", b"b[i]", b"out[i] = x + bias", b"x + bias", b"y * factor", b"total += y * factor",
        b"i += 1", b"a[i]", b"b[i]", b"out[i] = x - y", b"i += 1",
        b"a[i]", b"b[i]", b"out[i] = x - y", b"x - y", b"i += 1",
        b"a[i]", b"b[i]", b"c[i]", b"out[i] = x - y", b"x - y", b"y + z", b"total += y + z", b"i += 1",
        b"xs[i + 2]", b"out[i + 2] = xs[i + 2]", b"", b"", b"i + 2", b"i += 1"])
    check_mapped_fixture("four_inputs", [
        b"a[i]", b"b[i]", b"c[i]", b"d[i]", b"out[i] = (x as float) - y",
        b"(z as int) + w", b"total += (z as int) + w", b"i += 1"])
    header, bodies, options = check_mapped_fixture("mixed_stores", [
        b"a[i]", b"b[i]", b"out[i] = item", b"i += 1",
        b"a[i]", b"b[i]", b"out[i] = item", b"a[i] + (b[i] as int)", b"total += item", b"i += 1",
        b"a[i]", b"out[i] = item as float", b"total += item", b"i += 1"])
    # A float output cannot be the same MIR handle as the integer input.
    store = struct.pack("<IIIB", 1, 0, 31, 3)
    assert bodies["mixed_product"].count(store) == 1
    bad = bodies["mixed_product"].replace(store, struct.pack("<IIIB", 1, 1, 31, 3))
    reject(header + struct.pack("<I", 1) + bad, "conflicting MIR store element types",
           "mixed_product", *options)
    header, bodies, options = check_mapped_fixture("store_loops", [
        b"a[i]", b"out[i] = a[i] * k + 1.0", b"i += 1",
        b"xs[i]", b"out[i] = item * 2 + 1", b"item * 2", b"item * 2 + 1", b"total += item", b"i += 1",
        b"a[i]", b"b[i]", b"out[i] = product", b"i += 1"])
    # The scalar continuation still requires a well-typed store descriptor.
    store = struct.pack("<BIIIBBBBIIB", 1, 1, 0, 31, 3, 6, 3, 2, 1, 31, 3)
    assert bodies["scale"].count(store) == 1
    for offset, value, error in [
        (1, 0, "invalid MIR loop store count"),
        (5, 2, "expected borrowed MIR store destination"),
        (13, 2, "invalid MIR store lane"),
        (15, 1, "unexpected MIR tag"),
        (17, 2, "expected borrowed MIR store input"),
    ]:
        bad = bytearray(store)
        bad[offset] = value
        data = header + struct.pack("<I", 1) + bodies["scale"].replace(store, bad)
        reject(data, error, "scale", *options)

    check_mapped_fixture("masks", [b"xs[i]", b"i += 1"] * 3 + [
        b"xs[i]", b"acc += xs[i]", b"i += 1", b"xs[i]", b"acc += 1", b"i += 1",
        b"xs[i]", b"xs[i] + 1", b"i += 1"])
    header, bodies, options = check_mapped_fixture("counts", [
        b"xs[i]", b"n += 1", b"i += 1"] * 6 + [b"a[i]", b"b[i]", b"n += 1", b"i += 1"] * 6)
    # Reject reserved predicate codes and wrong load types. A comparison
    # returns an integer mask even when both of its operands are floats.
    for name, kind, bad, error in [
        ("count_int_eq", 68, 70, "unsupported MIR reduction operation"),
        ("count_float_eq", 76, 78, "unsupported MIR reduction operation"),
        ("count_float_eq", 76, 68, "unexpected MIR tag"),
    ]:
        term = bytes([3, kind, 2])
        assert bodies[name].count(term) == 1
        data = header + struct.pack("<I", 1) + bodies[name].replace(term, bytes([3, bad, 2]))
        reject(data, error, name, *options)

    header, bodies, options = check_mapped_fixture("rounded", [
        b"a[i]", b"b[i]", b"i += 1", b"xs[i]", b"i += 1", b"xs[i]", b"i += 1"])
    # ROUND32 expects a floating expression even in a nested operand.
    term = bytes([4, 81, 3, 12, 4, 81, 2])
    body = bodies["singles_dot"]
    assert body.count(term) == 1
    for kind, error in [(80, "unsupported MIR reduction term"), (38, "unexpected MIR tag")]:
        data = header + struct.pack("<I", 1) + body.replace(term, term[:5] + bytes([kind, 2]))
        reject(data, error, "singles_dot", *options)

    mixed_dot_checks(fixture_bodies, reject)
    check_mapped_fixture("mixed_dot", [
        b"a[i]", b"b[i + offset]", b"", b"i + offset", b"i += 1"] * 2 + [
        b"a[i]", b"b[i]", b"a[i] * (b[i] as int)", b"acc += a[i] * (b[i] as int)", b"i += 1"])

    check_mapped_fixture("dot", [
        b"a[i]", b"b[i]", b"i += 1",
        b"a[i]", b"b[i]", b"a[i] * b[i]", b"acc += a[i] * b[i]", b"i += 1",
        # Coil's generated length-minus-offset check has no source span.
        b"a[i]", b"b[i + offset]", b"", b"a[i] + scale", b"i + offset",
        b"(a[i] + scale) * b[i + offset]", b"acc += (a[i] + scale) * b[i + offset]", b"i += 1",
        b"a[i]", b"b[i]", b"i += 1"])
    header, bodies, options = check_mapped_fixture("mapped", [
        b"xs[i]", b"i + scale", b"xs[i] * (i + scale)", b"acc += xs[i] * (i + scale)", b"i += 1",
        b"xs[i]", b"i += 1", b"xs[i]", b"numerator / xs[i]", b"acc += numerator / xs[i]", b"i += 1",
        b"xs[i]", b"xs[i] - shift", b"acc *= xs[i] - shift", b"i += 1",
        b"xs[i]", b"i + bias", b"i + bias + 1", b"(i + bias) * (i + bias + 1)",
        b"(i + bias) * (i + bias + 1) / 2", b"i += 1",
        b"xs[i]", b"xs[i] / 2", b"(xs[i] / 2) * 3", b"acc += (xs[i] / 2) * 3", b"i += 1"])

    def change(name, original, replacement, diagnostic):
        assert bodies[name].count(original) == 1
        data = header + struct.pack("<I", 1) + bodies[name].replace(original, replacement)
        reject(data, diagnostic, name, *options)

    # xs[i] * (i + scale). The position is internal and must agree with
    # the Index leaf. The view can only come from the borrowed input.
    pos = struct.pack("<BIBI", 66, 32, 1, 33)
    change("weighted_sum", pos, struct.pack("<BIBI", 66, 32, 1, 1), "invalid MIR lane position")
    change("weighted_sum", pos, struct.pack("<BIB", 66, 32, 0), "invalid MIR reduction inputs")
    load = struct.pack("<BIIB", 2, 0, 25, 1)
    scale = struct.pack("<BIB", 0, 2, 1)
    term = bytes([3, 2]) + load + bytes([3, 0, 1]) + scale
    for replacement, diagnostic in [
        (bytes([3, 12]) + term[2:], "unsupported MIR reduction operation"),
        (term.replace(load, scale), "invalid MIR reduction inputs"),
        # Three distinct offsets exceed the two-view budget of one expression.
        (term.replace(scale, bytes([3, 0]) + struct.pack("<BIIB", 2, 0, 1, 1)
                      + struct.pack("<BIIB", 2, 0, 2, 1)), "unsupported MIR reduction term"),
        (term.replace(scale, struct.pack("<BIIB", 2, 1, 25, 1)), "expected borrowed MIR reduction input"),
        (term.replace(load, struct.pack("<BIIB", 2, 1, 25, 1)), "expected borrowed MIR reduction input"),
        (bytes([3, 0]) * 65 + term + scale * 65, "MIR reduction expression too deep"),
    ]:
        change("weighted_sum", term, replacement, diagnostic)
    change("weighted_float", bytes([4, 38, 1]), bytes([4, 37, 1]), "unsupported MIR reduction term")


def reductions():
    header, bodies = fixture_bodies("reduce")
    names = ["total", "parity", "product", "common_bits", "any_bits", "sum_float", "product_float",
             "sum_single", "product_single", "parity_range", "total_range", "single_range"]
    path = Path("target/reduce.cnmir")
    path.write_bytes(header + struct.pack("<I", len(names)) + b"".join(bodies[n] for n in names))
    source = Path("adapters/fixtures/reduce.coil").read_bytes()
    for arch in ("x86_64", "aarch64", "riscv64"):
        run = subprocess.run(["target/test-section", arch, ",".join(names), path,
                              "--coil-unwind", "report_panic"], capture_output=True, check=True)
        optimized = subprocess.run(["target/test-section", arch, ",".join(names), path,
                                    "--coil-unwind", "report_panic", "--optimize"],
                                   capture_output=True, check=True)
        assert optimized.stderr == run.stderr, arch
        obj = Path(f"target/{arch}-reduce.o")
        obj.write_bytes(run.stdout)
        Path(f"target/{arch}-reduce-opt.o").write_bytes(optimized.stdout)
        for variant in (obj, Path(f"target/{arch}-reduce-opt.o")):
            symbols = subprocess.check_output(["nm", "-u", variant])
            assert b"!fold" not in symbols and b"coil_native_view" in symbols
        rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
        assert [source[r[4]:r[5]].strip() for r in rows] == [
            b"xs[i]", b"acc += xs[i]", b"i += 1", b"xs[i]", b"i += 1",
            b"xs[i]", b"acc * xs[i]", b"i += 1", b"xs[i]", b"i += 1", b"xs[i]", b"i += 1",
            b"xs[i]", b"i += 1", b"xs[i]", b"i += 1",
            b"xs[i]", b"i += 1", b"xs[i]", b"i += 1", b"xs[i]", b"i += 1",
            b"xs[i]", b"acc += xs[i]", b"i += 1", b"xs[i]", b"i += 1"]
    for suffix, flags in (("", []), ("-opt", ["--optimize", "--unwind-tables"])):
        rvv = subprocess.run(["target/test-section", "riscv64+v", ",".join(names), path,
                              "--coil-unwind", "report_panic", *flags], capture_output=True, check=True)
        assert rvv.stderr == run.stderr
        obj = Path(f"target/rvv-reduce{suffix}.o")
        obj.write_bytes(rvv.stdout)
        attrs = subprocess.check_output(["readelf", "-A", obj])
        assert b"_v1p0" in attrs and b"zvl128b1p0" in attrs
        assert (b".eh_frame" in subprocess.check_output(["readelf", "-SW", obj])) == bool(flags)
        packed = elf_functions(obj)
        base = elf_functions(Path(f"target/riscv64-reduce{suffix}.o"))
        for name, opcode in (("common_bits", 0x26000057), ("any_bits", 0x2a000057),
                             ("parity", 0x2e000057), ("parity_range", 0x2e000057)):
            # Ignore the three vector register fields in the vv encoding.
            assert any(word & 0xfe00707f == opcode for word, in struct.iter_unpack("<I", packed[name])), name
            assert not any(word & 0x7f == 0x57 for word, in struct.iter_unpack("<I", base[name])), name
    parity = header + struct.pack("<I", 1) + bodies["parity"]
    reject(parity, "invalid MIR unwind symbol", "parity", "--coil-unwind", "coil_native_view")
    rounded = header + struct.pack("<I", 1) + bodies["sum_single"]
    term = bytes([3, 5, 4, 81, 2])
    assert rounded.count(term) == 1
    for offset, value in [(3, 80), (4, 1)]:
        bad = bytearray(term)
        bad[offset] = value
        reject(rounded.replace(term, bad), "unsupported MIR reduction term", "sum_single", "--coil-rc")
    floating = header + struct.pack("<I", 1) + bodies["sum_float"]
    fp = struct.pack("<BIBIIBIBBBIIBII", 66, 26, 0, 2, 5, 0, 1, 3, 0, 2, 0, 19, 3, 0, 27)
    assert floating.count(fp) == 1
    for offset, value, error in [
        (15, 2, "wrong type for MIR"),
        (19, 1, "unexpected MIR tag"),
        (20, 2, "unsupported MIR reduction"),
        (20, 7, "unsupported MIR reduction"),
        (30, 1, "unexpected MIR tag"),
    ]:
        bad = bytearray(fp)
        bad[offset] = value
        reject(floating.replace(fp, bad), error, "sum_float", "--coil-rc")
    single = header + struct.pack("<I", 1) + bodies["total"]
    fold = struct.pack("<BIBIIBIBBBIIBII", 66, 26, 0, 1, 5, 0, 1, 1, 0, 2, 0, 19, 1, 0, 27)
    assert single.count(fold) == 1
    for offset, value, error in [
        (19, 2, "unexpected MIR tag"),
        (20, 5, "unsupported MIR reduction"),
        (21, 7, "unsupported MIR reduction"),
        (22, 1, "expected borrowed MIR reduction input"),
        (30, 2, "unexpected MIR tag"),
        (31, 1, "expected borrowed MIR store destination"),
        (35, 26, "duplicate definition"),
    ]:
        bad = bytearray(fold)
        bad[offset] = value
        reject(single.replace(fold, bad), error, "total", "--coil-rc")
    retain = struct.pack("<BIIB", 52, 30, 17, 0)
    assert single.count(retain) == 1
    reject(single.replace(retain, struct.pack("<BIIB", 52, 30, 1, 0)),
           "wrong MIR reduction return", "total", "--coil-rc")


def retained_elements():
    header, bodies = fixture_bodies("elements")
    path = Path("target/elements.cnmir")
    names = ["read_text", "read_row", "cell", "size_row", "deep", "name_at", "adjacent", "last_cell", "across",
             "head_or", "pick_column", "probe_row"]
    path.write_bytes(header + struct.pack("<I", len(names)) + b"".join(bodies[n] for n in names))
    source = Path("adapters/fixtures/elements.coil").read_bytes()
    for arch in ("x86_64", "aarch64", "riscv64"):
        run = subprocess.run(["target/test-section", arch, ",".join(names), path,
                              "--coil-unwind", "report_panic"], capture_output=True, check=True)
        Path(f"target/{arch}-elements.o").write_bytes(run.stdout)
        rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
        assert [(r[0], r[1], source[r[4]:r[5]].strip()) for r in rows] == [
            (0, 0, b"xs[i]"), (1, 1, b"xs[i]"),
            (2, 2, b"xs[i]"), (3, 2, b"xs[i][j]"), (4, 3, b"xs[i]"),
            (5, 4, b"xs[i]"), (6, 4, b"xs[i][j]"), (7, 4, b"xs[i][j][k]"),
            (8, 5, b"xs[i]"), (9, 5, b"xs[i][j]"),
            (10, 6, b"xs[i]"), (11, 6, b"row[j]"), (12, 6, b"row[j + 1]"),
            (13, 6, b"j + 1"), (14, 6, b"row[j] + row[j + 1]"),
            (15, 7, b"xs[i]"), (16, 7, b"xs[i][xs[i].len() - 1]"),
            (17, 7, b"xs[i].len() - 1"), (18, 8, b"xs[i]"), (19, 8, b"xs[i][0]"),
            (20, 8, b"xs[j]"), (21, 8, b"xs[j][0]"), (22, 8, b"xs[i][1]"),
            (23, 8, b"xs[i][0] + xs[j][0]"), (24, 8, b"xs[i][0] + xs[j][0] + xs[i][1]"),
            (25, 9, b"xs[i]"), (26, 9, b"row[0]"),
            (27, 10, b"xs[i]"), (28, 10, b"row[1]"), (29, 10, b"row[0]"),
            (30, 11, b"xs[i]"), (31, 11, b"row[j]"), (32, 11, b"j += 1")]
    pick = header + struct.pack("<I", 1) + bodies["pick_column"]
    # Move the row definition into only one arm. The sibling still
    # uses it, so merely finding a definition in the body is insufficient.
    load_row = struct.pack("<BIIIB", 9, 3, 0, 1, 0)
    branch = struct.pack("<BIII", 1, 2, 2, 1)
    before = struct.pack("<I", 1) + load_row + branch + struct.pack("<II", 1, 2)
    after = struct.pack("<I", 0) + branch + struct.pack("<II", 1, 3) + load_row
    assert pick.count(before) == 1
    reject(pick.replace(before, after), "value does not dominate its use", "pick_column", "--coil-rc")
    # A store decoded after the borrowing arm must still close the path.
    read = struct.pack("<BIIIB", 9, 6, 3, 5, 0)
    store = struct.pack("<BIIIIB", 55, 6, 0, 1, 5, 0)
    assert pick.count(read) == 1
    reject(pick.replace(read, store), "requires a read-only body", "pick_column", "--coil-rc")
    reject(pick.replace(read, struct.pack("<BIIIB", 9, 6, 7, 5, 0)),
           "missing MIR value v7", "pick_column", "--coil-rc")
    # Replace a scalar constant with a store. The old row cannot be
    # reused after a possible mutation of the enclosing vector.
    adjacent = header + struct.pack("<I", 1) + bodies["adjacent"]
    one = struct.pack("<BQI", 0, 1, 5)
    store = struct.pack("<BIIIIB", 55, 5, 0, 1, 2, 0)
    assert adjacent.count(one) == 1
    reject(adjacent.replace(one, store), "expected borrowed MIR heap parameter",
           "adjacent", "--coil-rc")
    # A scalar operation cannot discard a fresh borrow before its first use.
    first = struct.pack("<BIIIB", 9, 4, 3, 2, 0)
    assert adjacent.count(first) == 1
    last = struct.pack("<BIIIB", 9, 7, 3, 6, 0)
    assert adjacent.count(last) == 1
    unused = adjacent.replace(first, struct.pack("<BQI", 0, 0, 4))
    unused = unused.replace(last, struct.pack("<BQI", 0, 0, 7))
    reject(unused, "unused borrowed MIR vector", "adjacent", "--coil-rc")
    cell = header + struct.pack("<I", 1) + bodies["cell"]
    second = struct.pack("<BIIIB", 9, 4, 3, 2, 0)
    assert cell.count(second) == 1
    reject(cell.replace(second, struct.pack("<BIIIB", 9, 4, 0, 2, 0)),
           "expected immediately borrowed MIR vector", "cell", "--coil-rc")
    reject(cell.replace(second, bytes([55]) + second[1:]),
           "expected MIR index or length", "cell", "--coil-rc")
    size = header + struct.pack("<I", 1) + bodies["size_row"]
    length = struct.pack("<BII", 10, 3, 2)
    assert size.count(length) == 1
    reject(size.replace(length, struct.pack("<BII", 10, 3, 0)),
           "expected immediately borrowed MIR vector", "size_row", "--coil-rc")
    single = header + struct.pack("<I", 1) + bodies["read_text"]
    load = struct.pack("<BIIIB", 9, 2, 0, 1, 0)
    inc = struct.pack("<BIIB", 52, 3, 2, 0)
    ret = struct.pack("<BBI", 2, 1, 2)
    assert single.count(load + inc + ret) == 1
    for old, new, error in [
        (load, struct.pack("<BIIIB", 9, 0, 0, 1, 0), "expected fresh MIR element"),
        (inc, struct.pack("<BIIB", 52, 3, 0, 0), "expected final retain"),
        (inc, struct.pack("<BIIB", 53, 3, 2, 0), "missing MIR result retain"),
        (inc + ret, inc + struct.pack("<BBI", 2, 1, 0), "wrong retained MIR return"),
    ]:
        reject(single.replace(old, new), error, "read_text", "--coil-rc")


def indexed():
    header, bodies = fixture_bodies("samples")
    names = ["read_int", "read_float", "read_bool", "read_byte", "read_pair"]
    source = Path("adapters/fixtures/samples.coil").read_bytes()
    data = header + struct.pack("<I", len(names)) + b"".join(bodies[n] for n in names)
    path = Path("target/index.cnmir")
    path.write_bytes(data)
    for arch in ("x86_64", "aarch64", "riscv64"):
        run = subprocess.run(["target/test-section", arch, ",".join(names), path,
                              "bounds", "--coil-rc", "--sites"], capture_output=True, check=True)
        Path(f"target/{arch}-index.o").write_bytes(run.stdout)
        unwind = subprocess.run(["target/test-section", arch, ",".join(names), path,
                                 "--coil-unwind", "report_panic"], capture_output=True, check=True)
        assert unwind.stderr == run.stderr
        Path(f"target/{arch}-unwind.o").write_bytes(unwind.stdout)
        rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
        assert [(site, body, source[start:end].strip()) for site, body, _, _, start, end, _ in rows] == [
            (0, 0, b"xs[i]"), (1, 1, b"xs[i]"), (2, 2, b"xs[i]"), (3, 3, b"xs[i]"),
            (4, 4, b"xs[i]"), (5, 4, b"xs[j]"), (6, 4, b"xs[i] + xs[j]")]
    # Coil reports a one-based line and zero-based byte column here.
    start = rows[0][4]
    line = source[:start].count(b"\n") + 1
    column = start - source.rfind(b"\n", 0, start) - 1
    expected = f"panic: index out of bounds at adapters/fixtures/samples.coil:{line}:{column}"
    for engine in ("native", "wasm"):
        run = subprocess.run(["coil", "--engine", engine, "--root", "adapters/fixtures",
                              "--root", os.environ.get("COIL_STDLIB", "../coil-stdlib/src"),
                              "--auto-par", "off", "--fold-calls", "off", "testing/bounds.coil"],
                             capture_output=True, text=True)
        assert run.returncode == 1 and expected in run.stderr, run
    single = header + struct.pack("<I", 1) + bodies["read_int"]
    for symbol in ("read_int", "coil_native_unwind", "coil_native_len", "coil_native_index"):
        reject(single, "invalid MIR unwind symbol", "read_int", "--coil-unwind", symbol)
    reject(single, "without a trap handler", "read_int", "report", "--coil-unwind", "hook")
    reject(single, "without a trap handler", "read_int", "--coil-unwind")
    op = struct.pack("<BIIIB", 9, 2, 0, 1, 0)
    assert single.count(op) == 1
    for args, error in [
        ((2, 1, 1, 0), "expected borrowed MIR heap parameter"),
        ((0, 0, 1, 0), "expected fresh MIR element"),
        ((2, 0, 0, 0), "unsupported MIR type 3"),
        ((2, 0, 1, 2), "invalid MIR index flag"),
    ]:
        reject(single.replace(op, struct.pack("<BIIIB", 9, *args)), error, "read_int", "--coil-rc")
    # A trusted upstream proof must not suppress the adapter's guard.
    for flag in (0, 1):
        path.write_bytes(single.replace(op, op[:-1] + bytes([flag])))
        obj = subprocess.check_output(["target/test-section", "x86_64", "read_int", path, "--coil-rc"])
        if flag == 0:
            checked = obj
        else:
            assert obj == checked


def emit_lookup(arch, names, path):
    run = subprocess.run(["target/test-section", arch, names, path,
                          "--coil-unwind", "report_panic"], capture_output=True)
    if run.returncode:
        raise RuntimeError(f"{arch} {path} exited {run.returncode}: "
                           f"{run.stderr.decode(errors='replace')}")
    return run


def indexed_writes():
    header, bodies = fixture_bodies("writes")
    path = Path("target/writes.cnmir")
    path.write_bytes(header + struct.pack("<I", len(bodies)) + b"".join(bodies.values()))
    source = Path("adapters/fixtures/writes.coil").read_bytes()
    for arch in ("x86_64", "aarch64", "riscv64"):
        run = emit_lookup(arch, ",".join(bodies), path)
        Path(f"target/{arch}-writes.o").write_bytes(run.stdout)
        rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
        assert [source[r[4]:r[5]] for r in rows] == [b"xs[i] = v"] * 4 + [
            b"xs[i]", b"xs[j]", b"xs[i] = xs[j]", b"xs[j] = a"]
    single = header + struct.pack("<I", 1) + bodies["write_float"]
    store = struct.pack("<BIIIIB", 55, 3, 0, 1, 2, 0)
    assert single.count(store) == 1
    for replacement, message in [
        (bytes([12]) + store[1:], "unsupported managed MIR instruction"),
        (bytes([61]) + store[1:], "unsupported managed MIR instruction"),
        (store[:-1] + bytes([2]), "invalid MIR index flag"),
        (struct.pack("<BIIIIB", 55, 3, 0, 1, 1, 0), "wrong type for MIR"),
        (struct.pack("<BIIIIB", 55, 3, 1, 1, 2, 0), "expected borrowed MIR heap parameter"),
    ]:
        reject(single.replace(store, replacement), message, "write_float", "--coil-rc")


def small_arrays():
    header, bodies = fixture_bodies("small")
    path = Path("target/small.cnmir")
    path.write_bytes(header + struct.pack("<I", len(bodies)) + b"".join(bodies.values()))
    source = Path("adapters/fixtures/small.coil").read_bytes()
    for arch in ("x86_64", "aarch64", "riscv64"):
        run = emit_lookup(arch, ",".join(bodies), path)
        obj = Path(f"target/{arch}-small.o")
        obj.write_bytes(run.stdout)
        assert subprocess.check_output(["nm", "-u", obj]).split() == [b"U", b"report_panic"]
        rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
        assert [(r[1], source[r[4]:r[5]]) for r in rows] == [(i, b"xs[i]") for i in range(5)]
    single = header + struct.pack("<I", 1) + bodies["lookup_int"]
    lo = struct.pack("<BBBIII", 4, 0, 0, 5, 2, 3)
    hi = struct.pack("<BBBIII", 4, 3, 0, 6, 2, 4)
    branch = struct.pack("<BIII", 1, 5, 10, 1)
    retain = struct.pack("<BIIB", 52, 33, 24, 0)
    for old, new, error in [
        (lo, struct.pack("<BBBIII", 4, 1, 0, 5, 2, 3), "unguarded MIR array fallback"),
        (hi, struct.pack("<BBBIII", 4, 3, 0, 6, 1, 4), "unguarded MIR array fallback"),
        (branch, struct.pack("<BIII", 1, 5, 1, 10), "unguarded MIR array fallback"),
        (retain, struct.pack("<BIIB", 52, 33, 22, 0), "unexpected MIR cleanup word"),
    ]:
        assert single.count(old) == 1
        reject(single.replace(old, new), error, "lookup_int", "--coil-rc")


def temporary_arrays():
    header, bodies = fixture_bodies("temporary")
    names = ",".join(bodies)
    path = Path("target/temporary.cnmir")
    path.write_bytes(header + struct.pack("<I", len(bodies)) + b"".join(bodies.values()))
    late_header, late = fixture_bodies("temporary", "-late")
    assert bodies.keys() == late.keys() and all(len(late[k]) < len(bodies[k]) for k in late)
    late_path = Path("target/temporary-late.cnmir")
    late_path.write_bytes(late_header + struct.pack("<I", len(late)) + b"".join(late.values()))
    source = Path("adapters/fixtures/temporary.coil").read_bytes()
    for arch in ("x86_64", "aarch64", "riscv64"):
        run = emit_lookup(arch, names, path)
        delayed = emit_lookup(arch, names, late_path)
        assert delayed.stdout == run.stdout and delayed.stderr == run.stderr
        obj = Path(f"target/{arch}-temporary.o")
        obj.write_bytes(run.stdout)
        assert subprocess.check_output(["nm", "-u", obj]).split() == [b"U", b"report_panic"]
        rows = [list(map(int, line.split())) for line in run.stderr.splitlines()]
        assert [(r[1], source[r[4]:r[5]]) for r in rows] == [(i, b"xs[i]") for i in range(len(bodies))]
    mixed = header + struct.pack("<I", 1) + bodies["table"]
    constant = struct.pack("<BqI", 0, -77, 2)
    assert mixed.count(constant) == 1
    reject(mixed.replace(constant, struct.pack("<BqI", 0, -77, 0)),
           "duplicate MIR temporary definition", "table", "--coil-rc")
    reject(mixed.replace(constant, struct.pack("<BqI", 0, -77, 4)),
           "expected MIR temporary input", "table", "--coil-rc")
    delayed_single = late_header + struct.pack("<I", 1) + late["lookup_int"]
    release = struct.pack("<BIIB", 53, 9, 3, 0)
    assert delayed_single.count(release) == 1
    reject(delayed_single.replace(release, struct.pack("<BIIB", 53, 9, 4, 0)),
           "unexpected MIR cleanup word", "lookup_int", "--coil-rc")
    single = header + struct.pack("<I", 1) + bodies["lookup_int"]
    read = struct.pack("<BIIIB", 9, 5, 3, 2, 0)
    free = struct.pack("<BIIB", 24, 6, 3, 0)
    clear = struct.pack("<BII", 20, 7, 3)
    for old, new, error in [
        (read, struct.pack("<BIIIB", 9, 0, 3, 2, 0), "duplicate MIR temporary definition"),
        (read, struct.pack("<BIIIB", 9, 5, 3, 9, 0), "invalid MIR temporary index"),
        (free, struct.pack("<BIIB", 24, 6, 4, 0), "unexpected MIR cleanup word"),
        (free, free[:-1] + bytes([1]), "unexpected MIR tag"),
        (clear, struct.pack("<BII", 20, 7, 4), "unexpected MIR cleanup word"),
    ]:
        assert single.count(old) == 1
        reject(single.replace(old, new), error, "lookup_int", "--coil-rc")


def arrays():
    header, bodies = fixture_bodies("samples")
    # Add a Bool token to the type table for the synthetic release.
    name = "size$own"
    body = bodies["size"]
    types = struct.pack("<II2B", 0, 2, 3, 0)
    assert body.count(types) == 1
    owned = struct.pack("<I", len(name)) + name.encode() + body[8:12] + bytes([255]) * 4 + body[16:]
    owned = owned.replace(types, struct.pack("<II3B", 0, 3, 3, 0, 2))
    read = struct.pack("<BII", 10, 1, 0)
    drop = struct.pack("<BIIB", 53, 2, 0, 0)
    single = struct.pack("<I", 1) + read
    assert owned.count(single) == 1
    prefix = header + struct.pack("<I", 1)
    reject(prefix + owned, "unreleased MIR parameter", name, "--coil-rc")
    reject(prefix + owned.replace(single, struct.pack("<I", 2) + drop + read),
           "MIR parameter already consumed", name, "--coil-rc")
    reject(prefix + body.replace(read, struct.pack("<BII", 10, 1, 1)),
           "expected borrowed MIR heap parameter", "size", "--coil-rc")
    reject(prefix + body, "expected managed MIR result", "size", "--retain-return", "retain_text")
    owned = owned.replace(single, struct.pack("<I", 2) + read + drop)
    names = "numbers,doubles,flags,octets,size,fits"
    data = header + struct.pack("<I", 7) + b"".join(bodies[n] for n in names.split(",")) + owned
    names += "," + name
    section = Path("target/samples.cnmir")
    section.write_bytes(data)
    for arch in ("x86_64", "aarch64", "riscv64"):
        obj = Path(f"target/{arch}-samples.o")
        obj.write_bytes(subprocess.check_output(
            ["target/test-section", arch, names, section, "--coil-rc"]))
        assert subprocess.check_output(["nm", "-u", obj]).split() == [
            b"U", b"coil_native_alloc", b"U", b"coil_native_len", b"U", b"coil_native_rc"]
    reject(data, "unsupported managed MIR instruction", names, "--retain-return", "retain_text")
    alloc = struct.pack("<BIB5I", 16, 2, 0, 3, 0, 1, 0, 1)
    inc = struct.pack("<BIIB", 52, 4, 2, 0)
    floats = struct.pack("<BIB4I", 16, 2, 0, 2, 1, 0, 1)
    for old, new, error in [
        (alloc, alloc[:-4] + struct.pack("<I", 2), "unsupported MIR array storage"),
        (floats, floats[:-4] + struct.pack("<I", 3), "unsupported MIR array storage"),
        (alloc, alloc[:6] + struct.pack("<I", 12289) + alloc[10:], "invalid MIR array size"),
        (alloc, alloc[:1] + bytes(4) + alloc[5:], "expected MIR array result"),
        (alloc, alloc[:10] + struct.pack("<I", 2) + alloc[14:], "unsupported MIR type 3"),
        (alloc + inc, alloc + bytes([53]) + inc[1:], "missing MIR result retain"),
        (alloc + inc, alloc + struct.pack("<BIIB", 52, 4, 1, 0), "expected final retain"),
    ]:
        assert data.count(old) == 1
        reject(data.replace(old, new), error, names, "--coil-rc")


def retained():
    header, bodies = fixture_bodies("retained")
    names = "choose_text,sign_text"
    data = header + struct.pack("<I", 2) + bodies["choose_text"] + bodies["sign_text"]
    section = Path("target/retained.cnmir")
    section.write_bytes(data)
    opts = ["--retain-return", "retain_text"]
    for arch in ("x86_64", "aarch64", "riscv64"):
        obj = Path(f"target/{arch}-retained.o")
        obj.write_bytes(subprocess.check_output(["target/test-section", arch, names, section, *opts]))
        assert subprocess.check_output(["nm", "-u", obj]).split() == [b"U", b"retain_text"]
        runtime = Path(f"target/{arch}-runtime.o")
        runtime.write_bytes(subprocess.check_output(
            ["target/test-section", arch, names, section, "--coil-rc"]))
        assert subprocess.check_output(["nm", "-u", runtime]).split() == [b"U", b"coil_native_rc"]
    reject(data, "invalid MIR import symbol", names, "coil_native_rc", "--coil-rc")
    reject(data, "retained returns only support", names, "--coil-rc", *opts)
    reject(data, "unsupported MIR type 3", names)
    reject(data, "invalid MIR import symbol", names, "retain_text", *opts)
    reject(data, "retained returns only support", names, *opts, "--allow-memory")
    # Replace the first branch's unconditional rc.inc of v1.
    inc = struct.pack("<BIIB", 52, 5, 1, 0)
    arm = struct.pack("<II", 1, 1) + inc
    assert data.count(arm) == 1
    for instructions, error in [
        ([], "expected exactly one retain"),
        ([inc, inc], "expected final retain"),
        ([inc[:-1] + struct.pack("<BI", 1, 0)], "unexpected MIR tag"),
        ([bytes([53]) + inc[1:]], "unsupported managed MIR instruction"),
        ([struct.pack("<BIIB", 52, 5, 2, 0)], "wrong retained MIR return"),
        ([struct.pack("<BIIB", 52, 5, 3, 0)], "expected final retain"),
        ([struct.pack("<BIIB", 52, 5, 0, 0)], "expected final retain"),
    ]:
        replacement = struct.pack("<II", 1, len(instructions)) + b"".join(instructions)
        reject(data.replace(arm, replacement), error, names, *opts)
        reject(data.replace(arm, replacement), error, names, "--coil-rc")
    # A synthetic $own twin for the same two-way branch. The real
    # compiler-generated three-way twin runs in check-runtime.sh.
    name = "choose_text$own"
    original = bodies["choose_text"]
    owned = struct.pack("<I", len(name)) + name.encode() + original[4 + len("choose_text"):]
    dec = struct.pack("<BIIB", 53, 5, 2, 0)
    other = struct.pack("<BIIB", 53, 6, 1, 0)
    owned = owned.replace(inc, dec).replace(struct.pack("<BIIB", 52, 6, 2, 0), other)
    owned = header + struct.pack("<I", 1) + owned
    section = Path("target/owned.cnmir")
    section.write_bytes(owned)
    for arch in ("x86_64", "aarch64", "riscv64"):
        obj = Path(f"target/{arch}-owned.o")
        obj.write_bytes(subprocess.check_output(["target/test-section", arch, name, section, "--coil-rc"]))
    reject(owned, "wrong MIR function name", name, *opts)
    prefix = struct.pack("<II", 1, 1) + dec
    assert owned.count(prefix) == 1
    for instructions, error in [
        ([], "unreleased MIR parameter"),
        ([dec, dec], "MIR parameter already consumed"),
        ([other], "MIR parameter already consumed"),
        ([inc], "unsupported owning MIR instruction"),
        ([struct.pack("<BIIB", 53, 5, 0, 0)], "expected owned MIR parameter"),
        ([dec[:-1] + struct.pack("<BI", 1, 0)], "unexpected MIR tag"),
    ]:
        replacement = struct.pack("<II", 1, len(instructions)) + b"".join(instructions)
        reject(owned.replace(prefix, replacement), error, name, "--coil-rc")
    # Jump to the second arm after dropping v2. Its other predecessor
    # still owns v2, so the two paths disagree at the join.
    ret = struct.pack("<BBIBI", 2, 1, 1, 0, 0)
    assert owned.count(prefix + ret) == 1
    joined = owned.replace(prefix + ret, prefix + struct.pack("<BI", 0, 2))
    reject(joined, "inconsistent MIR ownership at join", name, "--coil-rc")
    # Exercise both bit 63 and the first position in the next word.
    last = struct.pack("<BBIBI", 2, 1, 2, 0, 0)
    tail = owned[owned.index(other + last) + len(other + last):]
    end_name = owned.index(b"choose_text", owned.index(name.encode()) + len(name)) + len("choose_text")
    wide = (owned[:end_name] + struct.pack("<II", 0, 129) + bytes([3]) * 65 + bytes([2]) * 64
            + struct.pack("<66I", 65, *range(65)) + struct.pack("<BBIBIII", 3, 255, 0, 0, 1, 0, 64))
    drops = [struct.pack("<BIIB", 53, 65 + i, i, 0) for i in range(64)]
    wide += b"".join(drops) + struct.pack("<BBIBI", 2, 1, 64, 0, 0) + tail
    section = Path("target/owned-wide.cnmir")
    section.write_bytes(wide)
    assert subprocess.check_output(["target/test-section", "x86_64", name, section, "--coil-rc"])
    duplicate = wide.replace(drops[-1], struct.pack("<BIIB", 53, 128, 64, 0))
    reject(duplicate, "MIR parameter already consumed", name, "--coil-rc")
    print("Borrowed and owned parameter returns and invalid ownership transfers checked")


def factories():
    header, bodies = fixture_bodies("factory")
    def label(name):
        return struct.unpack_from("<I", bodies[name], 8 + len(name))[0]
    def binding(name, words):
        target, = [n for n in bodies if n.startswith(name + "::")]
        return f"{label(name)},{label(target)},{words}"
    def arms(parent):
        # Body order can differ from source order. Sort by source offset.
        targets = [n for n in bodies if n.startswith(parent + "::")]
        return [label(n) for n in sorted(targets, key=lambda n: int(n.split("@")[1][:-1]))]
    small, large = arms("pick_op")
    left, right = arms("joined")
    one, two, three = arms("nested")
    pick = label("pick_op")
    opts = ["--factory", binding("adder", 1), "invoke_add", "i64,i64,i64",
            "--factory", binding("adjust", 2), "invoke_add", "i64,i64,i64",
            "--factory", f"{pick},{small},1,{large},2", "invoke_pick", "i64,i64,i64",
            "--factory", f"{label('joined')},{left},1,{right},2", "invoke_pick", "i64,i64,i64",
            "--factory", f"{label('nested')},{one},1,{two},2,{three},3", "invoke_pick", "i64,i64,i64"]
    preset, configured = str(label("preset")), str(label("configured"))
    opts += ["--forward-factory", preset, configured,
             "--forward-factory", configured, str(label("nested"))]
    # Callers can precede both the factory and its lambda.
    names = ["combine", "rolling"] + [n for n in bodies if n not in ("combine", "rolling")]
    key = ",".join(names)
    data = header + struct.pack("<I", len(names)) + b"".join(bodies[n] for n in names)
    path = Path("target/factory.cnmir")
    path.write_bytes(data)
    for arch in ("x86_64", "aarch64", "riscv64"):
        obj = Path(f"target/{arch}-factory.o")
        obj.write_bytes(subprocess.check_output(["target/test-section", arch, key, path, *opts]))
        assert not subprocess.check_output(["nm", "-u", obj])
    consumers = ["combine", "rolling", "run_choice", "preset", "configured"]
    providers = [n for n in names if n not in consumers]
    def imported(name, types, capacity, dispatcher):
        return ["--import-factory", str(label(name)), name, types, str(capacity),
                dispatcher, "i64,i64,i64"]
    imports = (imported("adder", "i64,i64,i64", 2, "invoke_add")
               + imported("adjust", "i64,f64,bool,i64", 3, "invoke_add")
               + imported("pick_op", "i64,bool,i64,i64,i64", 3, "invoke_pick")
               + imported("joined", "i64,bool,i64,i64,i64", 3, "invoke_pick")
               + imported("nested", "i64,i64,i64,i64,i64", 4, "invoke_pick") + opts[-6:])
    def pack(group):
        return header + struct.pack("<I", len(group)) + b"".join(bodies[n] for n in group)
    for part, group, args in [("provider", providers, opts[:-6]), ("consumer", consumers, imports)]:
        section = Path(f"target/factory-{part}.cnmir")
        section.write_bytes(pack(group))
        for arch in ("x86_64", "aarch64", "riscv64"):
            obj = Path(f"target/{arch}-factory-{part}.o")
            obj.write_bytes(subprocess.check_output(
                ["target/test-section", arch, ",".join(group), section, *args]))
    # Imported callback indices must coexist with generated dispatchers.
    mixed = ["combine", "adjust", next(n for n in bodies if n.startswith("adjust::"))]
    section = Path("target/factory-mixed.cnmir")
    section.write_bytes(pack(mixed))
    remote = imported("adder", "i64,i64,i64", 1, "remote_add")
    obj = Path("target/factory-mixed.o")
    obj.write_bytes(subprocess.check_output(
        ["target/test-section", "x86_64", ",".join(mixed), section, *remote, *opts[4:8]]))
    assert subprocess.check_output(["nm", "-u", obj]).split() == [b"U", b"adder", b"U", b"remote_add"]
    reject(pack(mixed), "invalid MIR factory import", ",".join(mixed), *imports[:7], *opts[4:8])
    subset = pack(consumers)
    for field, value, error in [
        (4, "0", "invalid MIR factory import"),
        (4, "18", "invalid MIR factory import"),
        (3, "i64,i64,bool", "invalid MIR factory import"),
        (3, "i64,f64,i64", "MIR call signature mismatch"),
        (2, "invoke_add", "duplicate MIR factory import"),
        (6, "i64,bool,i64", "leading i64 handle"),
    ]:
        bad = imports.copy()
        bad[field] = value
        reject(subset, error, ",".join(consumers), *bad)
    reject(data, "cyclic MIR factory wrappers", key, *opts[:-1], preset)
    reject(data, "unknown MIR wrapper destination", key, *opts[:-1], "4294967280")
    reject(data, "wrong MIR factory wrapper call", key, *opts[:-1], str(pick))
    reject(data, "invalid MIR factory wrapper", key, *opts, *opts[-3:])
    reject(data, "missing MIR wrapper definition", key, *opts,
           "--forward-factory", "4294967280", configured)
    reject(data, "unsupported MIR type 3", key, *opts[:-6])
    # Both constructors have the same dispatcher. Substituting one
    # branch's result for the other still violates the storage contract.
    joined = bodies["joined"]
    phi = struct.pack("<BB6I", 7, 3, 10, 2, 1, 4, 2, 8)
    assert joined.count(phi) == 1
    wrong = joined.replace(phi, struct.pack("<BB6I", 7, 3, 10, 2, 1, 8, 2, 4))
    reject(data.replace(joined, wrong), "wrong MIR factory phi input", key, *opts)
    partial = joined.replace(phi, struct.pack("<BB4I", 7, 3, 10, 1, 1, 4))
    reject(data.replace(joined, partial), "unreturned MIR factory constructor", key, *opts)
    # Decode the return before either incoming arm.
    start = joined.index(struct.pack("<IIBIBI", 1, 2, 16, 4, 4, left))
    merge = joined.index(phi) - 8
    end = joined.index(phi) + len(phi) + struct.calcsize("<BBIBI")
    reordered = joined[:start] + joined[merge:end] + joined[start:merge] + joined[end:]
    early = Path("target/factory-early.cnmir")
    early.write_bytes(data.replace(joined, reordered))
    assert subprocess.check_output(["target/test-section", "x86_64", key, early, *opts])
    nested = bodies["nested"]
    inner = struct.pack("<BB6I", 7, 3, 20, 2, 3, 13, 4, 18)
    outer = struct.pack("<BB6I", 7, 3, 21, 2, 1, 6, 5, 20)
    assert nested.count(inner) == nested.count(outer) == 1
    # The outer join must use the inner result, never a specific leaf.
    bypass = nested.replace(outer, struct.pack("<BB6I", 7, 3, 21, 2, 1, 6, 5, 13))
    reject(data.replace(nested, bypass), "invalid nested MIR factory join", key, *opts)
    cycle = nested.replace(inner, struct.pack("<BB6I", 7, 3, 20, 2, 3, 13, 5, 20))
    reject(data.replace(nested, cycle), "invalid MIR factory predecessor", key, *opts)
    wrong = nested.replace(inner, struct.pack("<BB6I", 7, 3, 20, 2, 3, 18, 4, 13))
    reject(data.replace(nested, wrong), "wrong MIR factory phi input", key, *opts)
    # Strip the second branch's constructor and cleanup. A valid first
    # return must never authorize a later return of an uninitialized slot.
    arm = struct.pack("<IIBIBI", 2, 2, 16, 8, 4, large)
    body = bodies["pick_op"]
    start = body.index(arm)
    end = body.index(struct.pack("<BBIBI", 2, 1, 8, 0, 0), start)
    missing = body[:start] + struct.pack("<II", 2, 0) + body[end:]
    reject(data.replace(body, missing), "missing MIR factory return", key, *opts)
    reject(data, "invalid MIR factory constructor", key, *opts[:9],
           f"{pick},{small},2,{large},2", *opts[10:])
    reject(data, "unused MIR factory target", key, *opts[:9],
           opts[9] + ",4294967280,1", *opts[10:])
    reject(data, "conflicting MIR factory dispatchers", key, *opts[:9],
           f"{pick},{small},1", *opts[10:], "--factory", f"{pick},{large},2", "other", opts[11])
    reject(data, "unbound MIR closure factory", key, *opts[4:])
    reject(data, "invalid MIR factory constructor", key, "--factory", binding("adder", 2), *opts[2:])
    reject(data, "invalid MIR factory binding", key, "--factory", binding("adder", 0), *opts[2:])
    reject(data, "MIR factory must be defined locally", key, *opts,
           "--import", str(label("adder")), "other", "i64,i64,i64")
    ret = struct.pack("<BBIBI", 2, 1, 1, 0, 0)
    assert ret in bodies["adder"]
    bad = bodies["adder"].replace(ret, struct.pack("<BBIBI", 2, 1, 0, 0, 0))
    reject(data.replace(bodies["adder"], bad), "wrong MIR factory return", key, *opts)
    # A scalar select splits the MIR entry during lowering. The output
    # address must remain an entry argument even when the stores move.
    types = struct.pack("<I4B", 4, 0, 3, 3, 2)
    allocation = struct.pack("<I BIB6I", 2, 16, 1, 4, label(names[3]), 65537, 0, 1, 0, 1)
    extra = struct.pack("<I BQI BB4I", 4, 2, 1, 4, 70, 0, 5, 4, 0, 0)
    assert allocation in bodies["adder"] and types in bodies["adder"]
    split = bodies["adder"].replace(types, struct.pack("<I6B", 6, 0, 3, 3, 2, 2, 0), 1)
    split = split.replace(allocation, extra + allocation[4:-8] + struct.pack("<II", 5, 1))
    path = Path("target/factory-select.cnmir")
    path.write_bytes(data.replace(bodies["adder"], split))
    assert subprocess.check_output(["target/test-section", "x86_64", key, path, *opts])
    print("Returned closures, caller storage and invalid factory contracts checked")


def memory():
    header, bodies = fixture_bodies("raw")
    data = header + struct.pack("<I", len(bodies)) + b"".join(bodies.values())
    names = ",".join(bodies)
    Path("target/platform-memory.cnmir").write_bytes(
        header + struct.pack("<I", 2) + bodies["exchange64"] + bodies["move_range"]
    )
    path = Path("target/raw.cnmir")
    path.write_bytes(data)
    reject(data, "unsupported MIR host 270", names)
    single = header + struct.pack("<I", 1) + bodies["move_range"]
    reject(single, "unsupported MIR host 280", "move_range")
    # Change a valid two-argument host to copy without adding the third input.
    wrong = struct.pack("<BIBIBII", 28, 3, 0, 274, 0, 2, 0)
    assert data.count(wrong) == 1
    copy = struct.pack("<BIBIBII", 28, 3, 0, 280, 0, 2, 0)
    reject(data.replace(wrong, copy), "invalid MIR memory copy", names, "--allow-memory")
    load = struct.pack("<BIBIBII", 28, 2, 0, 270, 0, 1, 0)
    exchange = header + struct.pack("<I", 1) + bodies["exchange8"]
    assert exchange.count(load) == 1
    bad = struct.pack("<BIBIBII", 28, 2, 0, 274, 0, 1, 0)
    reject(exchange.replace(load, bad), "invalid memory MIR signature", "exchange8", "--allow-memory")
    for arch in ("x86_64", "aarch64", "riscv64"):
        command = ["target/test-section", arch, names, path, "--allow-memory"]
        obj = Path(f"target/{arch}-raw.o")
        obj.write_bytes(subprocess.check_output(command))
        assert not subprocess.check_output(["nm", "-u", obj])
        # The frontend emits two separate host reads. Forwarding makes
        # the OR operands identical, then CSE reduces x | x to x.
        machine = {"x86_64": 62, "aarch64": 183, "riscv64": 243}[arch]
        plain = elf_functions(obj, machine)
        assert plain["read_byte"] != plain["repeated_byte"]
        optimized = Path(f"target/{arch}-raw-opt.o")
        optimized.write_bytes(subprocess.check_output(command + ["--optimize"]))
        code = elf_functions(optimized, machine)
        assert code["read_byte"] == code["repeated_byte"] == plain["read_byte"]
        # A supplied binding keeps a shared copy implementation even while
        # nearby raw loads and stores lower directly.
        external = Path(f"target/{arch}-raw-external.o")
        external.write_bytes(subprocess.check_output(
            command + ["--host", "280", "shared_copy", "i64,i64,i64,i64"]))
        relocs = subprocess.check_output(["readelf", "-rW", external], text=True)
        assert relocs.count("shared_copy") == 3, relocs
    for extra, error in [(["--host", "270", "load", "i64,i64"], b"invalid MIR host binding"),
                         (["--host", "280", "copy", "i64,i64"], b"signature mismatch"),
                         (["--allow-memory"], b"invalid option")]:
        result = subprocess.run(command + extra, capture_output=True)
        assert result.returncode and not result.stdout and error in result.stderr, result
    print("Raw memory lowering requires explicit permission")


def check():
    count = 0
    for fixture in ("integer", "floating", "boolean", "select"):
        for name, data in sections(fixture):
            path = Path(f"target/{name}.cnmir")
            path.write_bytes(data)
            for arch in ("x86_64", "aarch64", "riscv64"):
                for folder, flags in [("target", []), ("target/optimized", ["--optimize"])]:
                    actual = subprocess.check_output(["target/test-section", arch, name, path, *flags])
                    assert actual == Path(f"{folder}/{arch}-{name}.o").read_bytes(), (arch, name, flags)
                    count += 1
    reject(data, "invalid option", name, "--optimize", "--optimize")
    print(count, "binary MIR objects match the text adapter")


if __name__ == "__main__":
    check()
    negative_cases()
    recursion()
    group()
    pair_results()
    bindings()
    hosts()
    numeric()
    memory()
    header, bodies = fixture_bodies("atomic")
    assert list(bodies) == ["compare_word", "increment_word", "publish_word"]
    Path("target/atomic.cnmir").write_bytes(
        header + struct.pack("<I", len(bodies)) + b"".join(bodies.values())
    )
    callbacks()
    choices()
    captures()
    shared_dispatch()
    iteration()
    factories()
    owned_power()
    owned_arithmetic()
    owned_reads()
    owned_writes()
    managed_calls()
    lane_reads()
    constructors()
    niche_checks()
    forward_checks()
    child_checks()
    product_mutations()
    nested_writes()
    text_writes()
    indexed()
    retained_elements()
    reductions()
    mapped_reductions()
    extrema()
    temporary_arrays()
    small_arrays()
    indexed_writes()
    arrays()
    retained()
    locations()
    handled = subprocess.check_output(["target/test-section", "x86_64", "divide",
                                       "target/divide.cnmir", "report"])
    assert handled == Path("target/divide-handler.o").read_bytes()
