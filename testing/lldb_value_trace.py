"""Step through the traced function in LLDB and compare every visible value.

scripts/check-value-trace-lldb.sh imports this with a traced program loaded.
VALUE_TRACE is "object" for a linked object and "jit" for two live images.
The expected values are those of testing/value_trace.py.
"""

import os
import sys
import traceback
from pathlib import Path

import lldb

sys.path.insert(0, str(Path(__file__).parent))
from value_trace import PRESERVED, model

# LLDB names for the registers that the caller must see unchanged.
RENAMED = {"pc": "rip", "sp": "rsp"}


def signed(value):
    assert value.GetError().Success(), value
    return value.GetValueAsSigned()


def locals_of(frame):
    return {v.GetName(): signed(v) for v in frame.GetVariables(True, True, False, True)}


def source_line(frame):
    row = frame.GetLineEntry()
    return row.GetLine() if row.IsValid() and row.GetFileSpec().GetFilename() == "value_trace.c" else 0


class Session:
    def __init__(self, debugger):
        debugger.SetAsync(False)
        self.target = debugger.GetSelectedTarget()
        arch = self.target.GetTriple().split("-")[0]
        names = PRESERVED["x86_64" if arch == "x86_64" else "aarch64"]
        self.registers = [RENAMED.get(n, n) for n in names] if arch == "x86_64" else names
        self.stride = 1 if arch == "x86_64" else 4
        for name in ("trace_ready", "trace_stop"):
            stop = self.target.BreakpointCreateByName(name)
            assert stop.GetNumLocations() == 1, stop
        self.process = self.target.LaunchSimple(None, None, str(Path.cwd()))

    def thread(self):
        """The stopped thread. JIT programs also have runtime threads."""
        assert self.process.GetState() == lldb.eStateStopped, self.process
        for thread in self.process:
            if thread.GetStopReason() in (lldb.eStopReasonBreakpoint, lldb.eStopReasonPlanComplete):
                self.process.SetSelectedThread(thread)
                return thread
        raise AssertionError("no thread reached the expected stop")

    def run_to(self, address):
        stop = self.target.BreakpointCreateByAddress(address)
        self.process.Continue()
        thread = self.thread()
        assert thread.GetFrameAtIndex(0).GetPC() == address, thread
        self.target.BreakpointDelete(stop.GetID())
        return thread

    def kept(self, frame):
        values = [frame.FindRegister(name) for name in self.registers]
        assert all(v.IsValid() and v.GetError().Success() for v in values), self.registers
        return tuple(v.GetValueAsUnsigned() for v in values)

    def trace_call(self, base, want):
        """Return the offsets at which one call stopped."""
        thread = self.run_to(base)
        caller = thread.GetFrameAtIndex(1)
        back, stack = caller.GetPC(), caller.GetSP()
        seen, shown, suspended, kept = [], {}, [], set()
        while True:
            frame = thread.GetFrameAtIndex(0)
            if frame.GetPC() == back and frame.GetSP() == stack:
                break
            offset = frame.GetPC() - base
            assert 0 <= offset < 1 << 16, thread
            line = source_line(frame)
            # LLDB first stops before an inlined call. Entering it executes
            # nothing and only shows the frame of the inlined function.
            row = self.target.ResolveLoadAddress(frame.GetPC()).GetLineEntry()
            if line and row.GetLine() != line:
                thread.StepInto()
                frame = self.thread().GetFrameAtIndex(0)
                assert frame.GetPC() == base + offset, thread
                line = source_line(frame)
                assert line == row.GetLine(), (line, thread)
            names = [f.GetFunctionName() for f in thread]
            # Walk to the caller from every address, not only from calls.
            inner = ["mix", "follow"] if line in (21, 22) else ["follow"]
            assert names[:len(inner) + 1] == inner + ["run_trace"], (offset, line, names)
            kept.add(self.kept(thread.GetFrameAtIndex(len(inner))))
            values = locals_of(frame)
            if values:
                assert values == want[line], (offset, line, values, want.get(line))
                shown.setdefault(line, []).append(offset)
            seen.append(offset)
            thread.StepInstruction(True)
            thread = self.thread()
            if thread.GetFrameAtIndex(0).GetFunctionName() == "trace_stop":
                # The callee overwrote the preserved registers before stopping.
                names = [f.GetFunctionName() for f in thread]
                assert names[:4] == ["trace_stop", "probe", "follow", "run_trace"], names
                follow = thread.GetFrameAtIndex(2)
                assert source_line(follow) == line and locals_of(follow) == want[line], (line, locals_of(follow))
                kept.add(self.kept(thread.GetFrameAtIndex(3)))
                suspended.append(line)
                thread = self.run_to(follow.GetPC())
        assert set(shown) == set(want), (sorted(shown), sorted(want))
        assert suspended == [6, 12], suspended
        assert len(kept) == 1, ("the caller's registers changed", kept)
        for line, offsets in shown.items():
            assert len(offsets) == 1 or line in (6, 12), (line, offsets)
        assert len(shown[6]) > 2 and len(shown[12]) > 2, shown
        assert all(offset % self.stride == 0 for offset in seen), seen
        return seen

    def trace_image(self):
        frame = self.thread().GetFrameAtIndex(0)
        assert frame.GetFunctionName() == "trace_ready", frame
        # The host stores the entry address before this stop.
        where = self.target.FindFirstGlobalVariable("trace_base")
        if where.IsValid():
            at = where.GetLoadAddress()
        else:
            [found] = self.target.FindSymbols("trace_base")
            at = found.GetSymbol().GetStartAddress().GetLoadAddress(self.target)
        error = lldb.SBError()
        base = self.process.ReadUnsignedFromMemory(at, 8, error)
        assert error.Success(), error
        return [self.trace_call(base, model(3, 5)), self.trace_call(base, model(-4, 9))]


def check(debugger):
    mode = os.environ["VALUE_TRACE"]
    s = Session(debugger)
    paths = s.trace_image()
    assert paths[0] != paths[1], "both inputs took the same branch"
    s.process.Continue()
    if mode == "jit":
        assert s.trace_image() == paths, "two images stopped at different offsets"
        s.process.Continue()
    assert s.process.GetState() == lldb.eStateExited and s.process.GetExitStatus() == 0, s.process
    steps = Path(s.target.GetExecutable().GetDirectory(), "steps")
    if mode == "jit":
        assert steps.read_text() == repr(paths), "image and object offsets differ"
    steps.write_text(repr(paths))
    print(f"LLDB followed one value through {len(paths[0])} and {len(paths[1])} instructions ({mode})")


def __lldb_init_module(debugger, _):
    try:
        check(debugger)
    except BaseException:
        traceback.print_exc()
        sys.stdout.flush()
        sys.stderr.flush()
        os._exit(1)
