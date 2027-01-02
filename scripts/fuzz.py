#!/usr/bin/env python3
"""Run new random programs through every generator until the time is up.

Linux x86-64 with the emulators and cross compilers that CI installs. Each
finding is written to --out with the command that repeats it. The exit status
is 1 if there are any. See docs/fuzzing.md.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import random
import re
import signal
import subprocess
import sys
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parent.parent
BIN = Path("target/fuzz-bin")
CFLAGS = ["-O2", "-fasynchronous-unwind-tables", "-fomit-frame-pointer"]
LINUX = ("x86_64", "aarch64", "riscv64")
# Only for generators that run the code in Unicorn and need no C compiler.
DESKTOP = ("x86_64-windows", "x86_64-macos", "aarch64-macos")
# A failure line of testing/matrix.py or testing/differential.py.
REPORT = re.compile(r"(\S+) seed (\d+)(?: input \d+, ([^,]+),)? (\w+): (.*)")
LABEL = "fuzzing"


class Failure(Exception):
    """A command failed. The label groups it with others of its kind."""

    def __init__(self, label, text):
        super().__init__(text)
        self.label, self.text = label, text.strip() or "no output"


def run(command, label, timeout, out=None, good=(0,)):
    """Return the output. Stop the whole process group on a timeout."""
    with tempfile.TemporaryFile() as log, open(out or os.devnull, "wb") as data:
        process = subprocess.Popen([str(c) for c in command], stdout=data if out else log, stderr=log,
                                   start_new_session=True)
        try:
            code = process.wait(timeout)
        except subprocess.TimeoutExpired:
            code = None
        finally:
            if process.poll() is None:
                os.killpg(process.pid, signal.SIGKILL)
                process.wait()
        log.seek(0)
        text = log.read().decode(errors="replace")
    if code is None:
        raise Failure("timeout", f"{label} exceeded {timeout} seconds\n{text}")
    if code not in good:
        # An emulator dies from the signal of its guest, a shell adds 128.
        name = "crash" if code < 0 or code > 128 else label
        raise Failure(name, f"{text}\nexit status {code}")
    return text


def compiler(target, language="gcc"):
    arch = target.split("+")[0]
    return [language] if arch == "x86_64" else [f"{arch}-linux-gnu-{language}", "-static"]


def emulator(target, seed):
    if target == "x86_64":
        return []
    if target == "aarch64":
        # Newer CPUs authenticate return addresses, which is slow to emulate.
        return ["qemu-aarch64", "-cpu", "cortex-a57"]
    # A static guest libc can need more than the baseline.
    return ["qemu-riscv64", "-cpu", f"max,vlen={(128, 256, 512)[seed % 3]}"]


class Generator:
    """One source of random programs. A batch checks consecutive seeds."""
    targets = LINUX
    batch = 1
    weight = 1
    reduces = False
    package = None  # Coil program to build, its output and extra flags

    def build(self):
        if self.package:
            source, output, *flags = self.package
            run([os.environ.get("COIL", "coil"), "package", "--fold-calls", "off", *flags, "--root", "src",
                 "--root", "testing", "--root", os.environ.get("COIL_STDLIB", "../coil-stdlib/src"),
                 source, "-o", output], "build", 1200)

    def check(self, target, seed, count, work):
        """Return the findings as (seed, variant, label, text). Raise Failure for the batch."""
        raise NotImplementedError


class Graphs(Generator):
    """A harness that runs many seeds in one process and reduces a failure."""
    reduces = True

    def __init__(self, harness, *args, **options):
        self.harness = [sys.executable, "-B", harness, "--random-only"]
        self.package = args
        vars(self).update(options)

    def check(self, target, seed, count, work):
        text = run([*self.harness, "--keep-going", "--arch", target, "--seed", seed, "--count", count],
                   "harness", 120 + 4 * count, good=(0, 1))
        found = []
        for line in text.splitlines():
            if match := REPORT.fullmatch(line):
                _, number, variant, label, reason = match.groups()
                found.append([int(number), variant or "", label, reason])
            elif found:
                found[-1][3] += "\n" + line
        if not found and " passed" not in text:
            raise Failure("harness", text)
        return found

    def reduce(self, target, seed):
        try:
            text = run([*self.harness, "--arch", target, "--seed", seed, "--count", "1"],
                       "reduction", 900, good=(0, 1))
        except Failure as failure:
            return f"Reduction failed: {failure.text}"
        if saved := re.search(r"--replay (\S+)", text):
            text += Path(saved[1]).read_text()
        return text


class Loops(Generator):
    """Vectorized loops against their scalar form."""
    targets = (*LINUX, "riscv64+v")

    def __init__(self, group):
        self.group = group
        self.package = f"testing/{group}.coil", BIN / group

    def check(self, target, seed, count, work):
        run([BIN / self.group, target, seed], "compile", 120, work / "loops.o")
        run([*compiler(target), *CFLAGS, "-std=c11", f"tests/{self.group}.c", work / "loops.o",
             "-o", work / "run"], "link", 120)
        run([*emulator(target, seed), work / "run"], "run", 600)
        return []


class Signatures(Generator):
    """Vectors, scalars and records through calls, callbacks and a stack walk."""
    targets = (*LINUX, "riscv64+v")
    package = "testing/vector_signature.coil", BIN / "signatures"

    def check(self, target, seed, count, work):
        # GCC spends most of a run on the generated header at -O2.
        flags = [*CFLAGS, "-O1", "-std=gnu11", f"-I{work}"]
        if target.startswith("riscv64"):
            flags += ["-march=rv64gc", "-mabi=lp64d"]
        for mode, define in (("frames", []), ("plain", ["-DPLAIN"])):
            run([BIN / "signatures", "c", mode, seed], "compile", 120, work / "vector_signature.h")
            run([BIN / "signatures", target, mode, seed], "compile", 120, work / "signatures.o")
            run([*compiler(target), *flags, *define, "tests/vector_signature.c", work / "signatures.o",
                 "-o", work / "run"], "link", 120)
            run([*emulator(target, seed), work / "run"], "run", 120)
        return []


class Owners(Generator):
    """Typed programs over owned handles, with every host call failing in turn."""
    flags = ["-std=c++17", *CFLAGS, "-Iinterface"]

    def build(self):
        run(["c++", *self.flags, "-DPRODUCER", "-Itarget", "tests/typed_owners.cpp", "-Ltarget", "-larmature",
             f"-Wl,-rpath,{ROOT / 'target'}", "-o", BIN / "owners"], "build", 600)
        for target in self.targets:
            run([*compiler(target, "g++"), *self.flags, "-c", "tests/typed_owners.cpp",
                 "-o", BIN / f"owners-{target}.o"], "build", 600)

    def check(self, target, seed, count, work):
        for flags in range(4):
            run([BIN / "owners", target, flags, seed], "compile", 120, work / "owners.o")
            run([*compiler(target, "g++"), BIN / f"owners-{target}.o", work / "owners.o",
                 "-o", work / "run"], "link", 120)
            # The work grows with the square of the host calls. Rare programs need minutes under QEMU.
            run([*emulator(target, seed), work / "run", flags, seed], "run", 1800)
        return []


class Ranges(Generator):
    """Chains of checked arithmetic, run in this process's own architecture."""
    targets = ("x86_64",)
    batch = 100

    def build(self):
        run(["cc", "-std=c11", "-O2", "-Itarget", "-Iinterface", "-Iruntime", "tests/typed_ranges.c",
             "runtime/linux_jit.c", "-Ltarget", "-larmature", f"-Wl,-rpath,{ROOT / 'target'}",
             "-o", BIN / "ranges"], "build", 600)

    def check(self, target, seed, count, work):
        run([BIN / "ranges", seed, count], "run", 120 + 2 * count)
        return []


GENERATORS = {
    "matrix": Graphs("testing/matrix.py", "testing/matrix.coil", "target/test-matrix", "--release", "--allow-read",
                     targets=(*LINUX, *DESKTOP, "x86_64+popcnt+lzcnt+bmi1+bmi2", "riscv64+zba+zbb",
                              "x86_64-windows+popcnt+lzcnt+bmi1+bmi2", "wasm32", "wasm32+pointers"),
                     batch=100, weight=5),
    "integers": Graphs("testing/differential.py", "testing/compile.coil", "target/test-compile",
                       "--release", "--allow-read", targets=(*LINUX, *DESKTOP), batch=50),
    "loops": Loops("vector_counted"),
    "searches": Loops("vector_find"),
    "pairs": Loops("vector_pairs"),
    "signatures": Signatures(),
    "owners": Owners(),
    "ranges": Ranges(),
}


def signature(name, label, text):
    """Group failures by the message without its numbers, or by the kind of mismatch."""
    if label in ("calls", "memory", "outcome", "result", "effects", "timeout"):
        return f"{name} {label}"
    lines = [line.strip() for line in text.splitlines() if line.strip()] or [""]
    line, prefix = lines[0], f"{name} {label}: "
    if label != "run":  # A traceback ends with its cause.
        line = next((line for line in reversed(lines) if re.search(r"error|failed|assert", line, re.I)), line)
    if panic := re.search(r"panic: .*", text):  # Every generator can reach the same one.
        line, prefix = panic[0], ""
    line = re.sub(r"target/\S+", "FILE", line)
    line = re.sub(r"\S+ differs from .*", "a result differs", line)
    line = re.sub(r"0x[0-9a-fA-F]+|-?\d+", "N", line)
    return prefix + line[:100]


class Night:
    def __init__(self, names, opts):
        self.opts = opts
        self.lock = threading.Lock()
        self.next = {name: opts.seed for name in names}
        self.turn = dict.fromkeys(names, 0)
        self.spent = dict.fromkeys(names, 0.0)
        self.checked = dict.fromkeys(names, 0)
        self.groups = {}
        self.deadline = time.monotonic() + opts.minutes * 60

    def claim(self):
        """Give the next batch to the generator that is furthest behind its share of the time."""
        with self.lock:
            left = [n for n in self.next if not self.opts.count or self.next[n] < self.opts.seed + self.opts.count]
            if not left or not self.opts.count and time.monotonic() > self.deadline:
                return None
            name = min(left, key=lambda n: self.spent[n] / GENERATORS[n].weight)
            generator, seed = GENERATORS[name], self.next[name]
            targets = self.opts.arch or generator.targets
            if self.opts.count:  # A fixed range runs on every target.
                count = min(generator.batch, self.opts.seed + self.opts.count - seed)
            else:
                count, targets = generator.batch, [targets[self.turn[name] % len(targets)]]
            self.next[name] += count
            self.turn[name] += 1
            self.spent[name] += 1  # Keeps idle workers from all choosing the same one.
            return name, seed, count, [t for t in targets if t in generator.targets]

    def work(self):
        while batch := self.claim():
            name, seed, count, targets = batch
            start = time.monotonic()
            for target in targets:
                self.check(name, target, seed, count)
            with self.lock:
                self.spent[name] += time.monotonic() - start - 1
                self.checked[name] += count * len(targets)

    def check(self, name, target, seed, count):
        try:
            with tempfile.TemporaryDirectory(dir=BIN) as work:
                found = GENERATORS[name].check(target, seed, count, Path(work))
        except Failure as failure:
            if count > 1:  # Find the seed that broke the batch.
                half = count // 2
                self.check(name, target, seed, half)
                self.check(name, target, seed + half, count - half)
                return
            found = [(seed, "", failure.label, failure.text)]
        for number, variant, label, text in found:
            self.record(name, target, number, variant, label, text)

    def record(self, name, target, seed, variant, label, text):
        key = signature(name, label, text)
        reduces = GENERATORS[name].reduces
        with self.lock:
            new = key not in self.groups
            group = self.groups.setdefault(key, dict(key=key, failures=[], reduced=None))
            group["failures"].append([name, target, seed, variant])
            # A program that can be reduced replaces an example that cannot.
            best = new or reduces and group["reduced"] is None
            if best:
                text = text if len(text) < 4000 else f"{text[:2000]}\n...\n{text[-2000:]}"
                replay = f"scripts/fuzz.py --only {name} --arch {target} --seed {seed} --count 1"
                group.update(text=text, replay=replay, reduced="" if reduces else None)
        if new:
            print(f"NEW {key}\n  {replay}", flush=True)
        if best and reduces:
            group["reduced"] = GENERATORS[name].reduce(target, seed)[-20000:]


def command(*args):
    try:
        return subprocess.run(args, capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return "unknown"


def describe(group, commit):
    """A Markdown report that stands on its own."""
    programs = list(dict.fromkeys((name, target, seed) for name, target, seed, _ in group["failures"]))
    names, targets = (", ".join(sorted({program[i] for program in programs})) for i in (0, 1))
    variants = sorted({failure[3] for failure in group["failures"] if failure[3]})
    lines = [f"Nightly fuzzing found this at commit {commit}. Repeat it with:", "",
             "```sh", group["replay"], "```", "",
             f"- Generators: {names}",
             f"- Targets: {targets}",
             f"- Failing programs: {len(programs)}, first " + "; ".join(" ".join(map(str, p)) for p in programs[:10])]
    if variants:
        lines.append(f"- Pipelines: {', '.join(variants)}")
    lines += ["", "Message:", "", "~~~~text", group["text"], "~~~~"]
    if group["reduced"]:
        lines += ["", "Reduced case:", "", "~~~~text", group["reduced"].strip(), "~~~~"]
    return "\n".join(lines) + "\n"


def report(directory, limit):
    """Open one GitHub issue per new group, in GITHUB_REPOSITORY, with gh."""
    found = json.loads((directory / "findings.json").read_text())
    issues = f"repos/{os.environ['GITHUB_REPOSITORY']}/issues"
    known = "\n".join(issue["body"] or "" for issue in json.loads(subprocess.check_output(
        ["gh", "api", f"{issues}?labels={LABEL}&state=open&per_page=100"])))
    opened = 0
    for group in found["groups"]:
        marker = f"<!-- fuzz: {group['key'].replace('-->', '')} -->"
        if marker in known:
            print(f"already open: {group['key']}")
        elif opened == limit:
            print(f"over the limit of {limit} new issues: {group['key']}")
        else:
            body = f"{marker}\n{describe(group, found['commit'])}"
            if url := os.environ.get("FUZZ_RUN_URL"):
                body += f"\nThe full report is attached to [this run]({url}).\n"
            subprocess.run(["gh", "api", issues, "--input", "-", "--silent"], check=True, text=True, input=json.dumps(
                dict(title=f"Fuzzing: {group['key']}", body=body, labels=[LABEL])))
            print(f"opened: {group['key']}")
            opened += 1


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--minutes", type=float, default=10, help="stop starting new programs after this long")
    parser.add_argument("--seed", type=int, help="first seed (default: random)")
    parser.add_argument("--count", type=int, help="check this many seeds on every target instead of using a time")
    parser.add_argument("--only", action="append", choices=GENERATORS, help="use only this generator")
    parser.add_argument("--arch", action="append", choices=sorted({t for g in GENERATORS.values() for t in g.targets}),
                        help="check only this target")
    parser.add_argument("--jobs", type=int, default=os.cpu_count())
    parser.add_argument("--out", type=Path, default=Path("target/fuzz"))
    parser.add_argument("--no-build", action="store_true", help="reuse the programs of an earlier run")
    parser.add_argument("--report", type=Path, metavar="DIR", help="open GitHub issues for the findings in DIR")
    parser.add_argument("--limit", type=int, default=5, help="most issues that --report opens")
    opts = parser.parse_args()
    if opts.report:
        return report(opts.report, opts.limit)
    if opts.seed is None:
        opts.seed = random.randrange(1000, 2000) * 1_000_000
    opts.out = opts.out.resolve()
    os.chdir(ROOT)
    os.environ["PATH"] = f"{ROOT / '.tools'}:{os.environ['PATH']}"
    names = [n for n in opts.only or GENERATORS
             if not opts.arch or set(opts.arch) & set(GENERATORS[n].targets)]
    if not names:
        parser.error("no generator has this target")
    commit = command("git", "rev-parse", "HEAD")
    BIN.mkdir(parents=True, exist_ok=True)
    if not opts.no_build:
        try:
            if {"owners", "ranges"} & set(names):
                run(["scripts/build-library.sh"], "build", 1200)
            with ThreadPoolExecutor(opts.jobs) as pool:
                list(pool.map(lambda name: GENERATORS[name].build(), names))
        except Failure as failure:
            sys.exit(failure.text)
    night = Night(names, opts)
    print(f"Fuzzing {', '.join(names)} from seed {opts.seed}", flush=True)
    with ThreadPoolExecutor(opts.jobs) as pool:
        for worker in [pool.submit(night.work) for _ in range(opts.jobs)]:
            worker.result()
    groups = sorted(night.groups.values(), key=lambda g: -len(g["failures"]))
    opts.out.mkdir(parents=True, exist_ok=True)
    (opts.out / "findings.json").write_text(json.dumps(
        dict(commit=commit, seed=opts.seed, checked=night.checked, groups=groups), indent=1))
    summary = ["# Fuzzing", "", f"Commit {commit}, first seed {opts.seed}.", "",
               "| Generator | Programs | Minutes |", "| --- | ---: | ---: |",
               *(f"| {n} | {night.checked[n]} | {night.spent[n] / 60:.1f} |" for n in names), ""]
    for group in groups:
        summary += [f"## {group['key']}", "", describe(group, commit)]
    if not groups:
        summary.append("No failures.")
    (opts.out / "summary.md").write_text("\n".join(summary) + "\n")
    print("\n".join(summary))
    return 1 if groups else 0


if __name__ == "__main__":
    sys.exit(main())
