"""Exercise a returning runtime hook followed by a native trap."""
import resource
import signal
import struct
import subprocess
import sys

arch, binary, obj = sys.argv[1:]
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
result = subprocess.run(["scripts/run-linux-fixture.sh", arch, binary,
                         "tests/typed_division_run.c", "tests/write_report.S", obj],
                        stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30)
expected = struct.pack("<QQQ", 0xabcdef012345678a, 7, 0xfedcba9876543210)
assert result.stdout == expected, (arch, result.stdout.hex(), result.stderr)
trap = signal.SIGILL if arch == "x86_64" else signal.SIGTRAP
assert result.returncode == -trap, (arch, result.returncode, result.stderr)
