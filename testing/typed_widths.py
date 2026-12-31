"""Check successful C calls, then require a reporter record and a hardware trap."""
import resource
import signal
import struct
import subprocess
import sys

arch, binary, obj = sys.argv[1:]
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
subprocess.run(["scripts/run-linux-fixture.sh", arch, binary, "-DCHECK_TRAPS",
                "tests/typed_width_run.c", "tests/write_report.S", obj], check=True, timeout=30)
runner = [] if arch == "x86_64" else ["qemu-" + arch]
trap = signal.SIGILL if arch == "x86_64" else signal.SIGTRAP
# Each width exercises the same operation and reason sequence.
checks = [(20, 1), (21, 1), (22, 1), (41, 1), (41, 2), (43, 2),
          (36, 4), (37, 4), (100, 3), (100, 1), (100, 1), (101, 5)]
for group, tag in enumerate((2, 12)):
    for i, (op, reason) in enumerate(checks):
        case = chr(ord("a") + group * len(checks) + i)
        result = subprocess.run([*runner, binary, case], capture_output=True, timeout=10)
        site = (1 << 32) + tag * 256 + op
        expected = struct.pack("<QQQ", 1, reason, site)
        assert result.stdout == expected, (arch, case, result.stdout.hex(), result.stderr)
        assert result.returncode == -trap, (arch, case, result.returncode, result.stderr)
