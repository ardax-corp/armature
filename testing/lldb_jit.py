"""Check JIT symbols, source lines and locals in LLDB, on Linux and macOS.

scripts/check-jit-lldb.sh imports this into LLDB with the example loaded.
"""

import sys
import traceback
from pathlib import Path

import lldb

NAMES = ["armature_test_entry", "armature_test_local", "armature_test_one", "armature_test_last"]
SOURCE = Path("examples/jit_debug.coil").read_text().splitlines()


def line_of(text):
    return next(i for i, line in enumerate(SOURCE, 1) if text in line)


class Session:
    def __init__(self, debugger):
        debugger.SetAsync(False)
        self.target = debugger.GetSelectedTarget()
        stop = self.target.BreakpointCreateByName("jit_test_checkpoint")
        assert stop.GetNumLocations() == 1, "no checkpoint in the host"
        self.local = self.target.BreakpointCreateByName(NAMES[1])
        self.local.SetEnabled(False)
        assert self.local.GetNumLocations() == 0
        self.process = self.target.LaunchSimple(None, None, str(Path.cwd()))
        self.check_stop("jit_test_checkpoint")

    def thread(self):
        return self.process.GetSelectedThread()

    def check_stop(self, name, reason=lldb.eStopReasonBreakpoint):
        assert self.process.GetState() == lldb.eStateStopped, self.process
        for thread in self.process:
            if thread.GetStopReason() == reason:
                self.process.SetSelectedThread(thread)
        frame = self.thread().GetFrameAtIndex(0)
        assert self.thread().GetStopReason() == reason and frame.GetFunctionName() == name, self.thread()

    def resume(self, name="jit_test_checkpoint"):
        self.process.Continue()
        self.check_stop(name)

    def read(self, address, count=1):
        error = lldb.SBError()
        out = []
        for i in range(count):
            out.append(self.process.ReadUnsignedFromMemory(address + 8 * i, 8, error))
            assert error.Success(), error
        return out

    def addresses(self):
        where = self.target.FindFirstGlobalVariable("jit_test_addresses")
        if where.IsValid():
            return self.read(where.GetLoadAddress(), 4)
        [found] = self.target.FindSymbols("jit_test_addresses")
        return self.read(found.GetSymbol().GetStartAddress().GetLoadAddress(self.target), 4)

    def describe(self, address):
        """Name of the symbol and source line at a loaded address."""
        found = self.target.ResolveLoadAddress(address)
        row = found.GetLineEntry()
        return found.GetSymbol().GetName(), row.GetLine() if row.IsValid() else 0

    def check_image(self, words, source):
        lines = [line_of("let outer = "), line_of("let inner = "), 0, 0] if source else [0] * 4
        assert [self.describe(at) for at in words] == list(zip(NAMES, lines)), [self.describe(at) for at in words]

    def check_gone(self, words):
        assert all(name not in NAMES for name, _ in map(self.describe, words)), words


def signed(value):
    return value.GetValueAsSigned()


def check(debugger):
    s = Session(debugger)
    a = s.addresses()
    s.check_image(a, True)
    assert s.read(a[2]) == [1] and s.read(a[3]) == [6]
    # A breakpoint by name follows every image that defines the function.
    assert s.local.GetNumLocations() == 2, s.local

    stop = s.target.BreakpointCreateByAddress(a[1])
    s.resume(NAMES[1])
    frames = [f.GetFunctionName() for f in s.thread()]
    assert frames[:3] == [NAMES[1], NAMES[0], "call_debug_entry"], frames
    assert len(frames) > 3 and all(frames), frames
    here = s.thread().GetFrameAtIndex(0)
    seen = {v.GetName(): v for v in here.GetVariables(True, True, False, True)}
    assert sorted(seen) == ["callback", "incoming", "offset_value", "recent", "saved_pc"], sorted(seen)
    assert signed(seen["incoming"]) == 42 and signed(seen["offset_value"]) == -17
    assert a[0] < seen["saved_pc"].GetValueAsUnsigned() < a[1]
    assert seen["callback"].GetValueAsUnsigned() == a[0]
    recent = seen["recent"]
    assert recent.GetLoadAddress() == a[3] and recent.GetByteSize() == 8
    assert signed(recent.GetChildMemberWithName("value")) == 42
    assert [signed(recent.GetChildMemberWithName("words").GetChildAtIndex(i)) for i in range(2)] == [42, 0]
    s.thread().StepInstruction(False)
    here = s.thread().GetFrameAtIndex(0)
    assert here.GetPC() > a[1] and len(here.GetVariables(True, True, False, True)) == 0
    # The unwind rules hold inside the prologue too.
    assert [f.GetFunctionName() for f in s.thread()] == frames
    s.target.BreakpointDelete(stop.GetID())

    s.resume()
    s.resume()
    b = s.addresses()
    assert not set(a) & set(b)
    s.check_image(a, True)
    s.check_image(b, False)
    assert s.read(a[3]) == [42] and s.read(b[3]) == [12]
    s.resume()
    s.check_gone(a)
    s.check_image(b, False)
    assert s.addresses() == b and s.read(b[3]) == [24]
    s.resume()
    s.check_gone(a + b)
    s.process.Continue()
    assert s.process.GetState() == lldb.eStateExited and s.process.GetExitStatus() == 0, s.process
    print("LLDB JIT symbols, source lines, scoped locals, caller frames and removal passed")


def __lldb_init_module(debugger, _):
    try:
        check(debugger)
    except BaseException:
        traceback.print_exc()
        sys.stdout.flush()
        sys.stderr.flush()
        import os
        os._exit(1)
