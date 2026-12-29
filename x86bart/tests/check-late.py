import ctypes
import os
import shutil
import sys
import tempfile
from functools import lru_cache
from pathlib import Path

build, cases, search = Path(sys.argv[1]).resolve(), int(sys.argv[2]), "--search" in sys.argv
sys.path[:0] = [str(build / f"runtime/_deps/{name}-src") for name in ("hypothesis", "sortedcontainers")]
from hypothesis import given, settings, strategies as st
from hypothesis.configuration import set_hypothesis_home_dir

NAMES = "pages", "flat", "faults"
PROGRAMS = {("pages", 0): 2127, ("flat", 0): 1240, ("faults", 0): 4902, ("faults", 3): 4534}
TOOLS = "", build / "frinc/cle/clets", build / "_deps/qemu-src/build/qgen", build / "frinc/frinc"


class Program:
    def __init__(self, folder, name, tools=None):
        folder.mkdir()
        self.library = ctypes.CDLL(shutil.copy(next((build / "runtime").glob("liblate.*")), folder))
        self.library.late_run.restype = self.library.late_open.restype = ctypes.c_char_p
        self.limit = ctypes.c_uint32()
        os.chdir(folder)
        self.check(self.library.late_open(NAMES.index(name), tools, ctypes.byref(self.limit)))
        os.chdir(build)

    def check(self, error):
        assert not error, error.decode()

    def run(self, clock, slice, level):
        state = (ctypes.c_uint32 * 13)()
        self.check(self.library.late_run(clock, slice, level, state))
        return [*state]


with tempfile.TemporaryDirectory() as work:
    tools = (ctypes.c_char_p * 4)(*map(os.fsencode, TOOLS))
    translated = {name: Program(Path(work, name), name, tools) for name in NAMES}
    interpreter = {name: Program(Path(work, f"{name}-plain"), name) for name in NAMES}


@lru_cache(None)
def interpreted(name, clock, level):
    return interpreter[name].run(clock, 4000, level)


set_hypothesis_home_dir(build / "hypothesis")
raised = st.one_of([st.tuples(st.just(program), st.integers(1, last)) for program, last in PROGRAMS.items()])


@settings(max_examples=cases, deadline=None, derandomize=not search)
@given(raised, st.integers(1, 4000))
def late_interrupt(raised, slice):
    (name, level), clock = raised
    program = translated[name]
    run = program.run(clock, slice, level)
    assert 0 <= run[0] - clock <= program.limit.value, f"raised {run[0] - clock} clocks late, at most {program.limit.value}"
    want = interpreted(name, run[0], level)
    assert run == want, "\n".join(f"{who} {' '.join(f'{v:x}' for v in state)}" for who, state in (("translated ", run), ("interpreter", want)))


if __name__ == "__main__":
    late_interrupt()
    print(f"late interrupt: ok, {cases} cases")
