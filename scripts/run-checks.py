#!/usr/bin/env python3
"""Run the commands on standard input, one per line, several at a time.

A command's output appears in one piece when it ends. All commands run, also
after a failure. List long ones first. Two commands must not write the same
file under target/, so give each script at most one line, except those that
only use a temporary directory.
"""
from concurrent.futures import ThreadPoolExecutor, as_completed
import os
import subprocess
import sys
import time


def run(command):
    start = time.monotonic()
    done = subprocess.run(["bash", "-euo", "pipefail", "-c", command], stdin=subprocess.DEVNULL,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return done, time.monotonic() - start


jobs = int(sys.argv[1]) if len(sys.argv) > 1 else os.cpu_count()
commands = [line.strip() for line in sys.stdin if line.strip() and not line.lstrip().startswith("#")]
if not commands:
    sys.exit("no commands on standard input")
grouped = os.getenv("GITHUB_ACTIONS") == "true"
failed = []
with ThreadPoolExecutor(jobs) as pool:
    pending = {pool.submit(run, command): command for command in commands}
    for future in as_completed(pending):
        command = pending[future]
        done, seconds = future.result()
        title = f"{command} ({seconds:.0f} s)"
        if done.returncode:
            failed.append(command)
            print(f"FAILED with status {done.returncode}: {title}", flush=True)
        else:
            print(f"::group::{title}" if grouped else f"== {title}", flush=True)
        sys.stdout.buffer.write(done.stdout)
        sys.stdout.flush()
        if grouped and not done.returncode:
            print("::endgroup::", flush=True)
if failed:
    sys.exit("\n".join([f"{len(failed)} of {len(commands)} commands failed:", *failed]))
print(f"{len(commands)} commands passed")
