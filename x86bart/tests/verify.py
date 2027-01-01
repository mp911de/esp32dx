import argparse
import enum
import fcntl
import os
import runpy
import shlex
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

tests = Path(__file__).resolve().parent
root = tests.parents[1]
sys.path.insert(0, str(root / "firmware/tools"))
from process_group import process_group

for stop in (signal.SIGTERM, signal.SIGHUP):
    signal.signal(stop, lambda *_: sys.exit(1))
parser = argparse.ArgumentParser(description="Run x86bart Mac verification")
parser.add_argument("scope", nargs="?", choices=("focused", "full"), default="full")
parser.add_argument("--build", type=Path, default=root / "firmware/build/bart-verify/mac")
parser.add_argument("--ratios", type=Path, metavar="INPUTS", help="include the five private ratio workloads")
args = parser.parse_args()
build = args.build.resolve()
qemu = build / "_deps/qemu-src"
build.mkdir(parents=True, exist_ok=True)
lock = (build / "verify.lock").open("a")
fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
logs = Path(tempfile.mkdtemp(prefix=time.strftime("run-%Y%m%d-%H%M%S-"), dir=build))
print(logs, flush=True)
started = time.monotonic()
os.environ["FRINC"] = str(build / "frinc/frinc")
os.environ.pop("PYTHONOPTIMIZE", None)
if not shutil.which("riscv32-esp-elf-gcc"):
    gcc = max((Path.home() / ".espressif/tools/riscv32-esp-elf").glob("*/*/bin/riscv32-esp-elf-gcc"))
    os.environ["PATH"] = f"{gcc.parent}:{os.environ['PATH']}"
python = [sys.executable, "-B"]
if args.ratios:
    args.ratios = args.ratios.resolve()
os.chdir(root)
results = []
Outcome = enum.Enum("Outcome", "PASSED TOO_SLOW FAILED TIMED_OUT")


def record(line):
    print(line, flush=True)
    with (logs / "summary.txt").open("a") as summary:
        print(line, file=summary)


def run_command(command, stream, timeout):
    with process_group(command, stream) as process:
        try:
            return Outcome.FAILED if process.wait(timeout) else Outcome.PASSED
        except subprocess.TimeoutExpired:
            print(f"Stopped after {timeout}s.", file=stream)
            return Outcome.TIMED_OUT


def gate(name, budget, *commands):
    path = logs / f"{name}.log"
    start = time.monotonic()
    with path.open("w") as stream:
        for command in commands:
            print(shlex.join(map(str, command)), file=stream, flush=True)
            outcome = run_command(command, stream, None if name == "build" else 60)
            if outcome is not Outcome.PASSED:
                break
    seconds = time.monotonic() - start
    slow = name != "build" and seconds > budget
    if slow and outcome is Outcome.PASSED:
        outcome = Outcome.TOO_SLOW
    state = "PASS" if outcome is Outcome.PASSED else "FAIL"
    results.append(outcome)
    record(f"{state:7} {name:23} {seconds:6.2f}s / {budget}s")
    if slow:
        record(f"{name} took longer than its limit of {budget}s.")
    if outcome in (Outcome.FAILED, Outcome.TIMED_OUT):
        print(path.read_text(errors="replace")[-1200:], flush=True)
    return outcome in (Outcome.PASSED, Outcome.TOO_SLOW)


focused = args.scope == "focused"
record(f"Mac {args.scope}, build {build}")
configure = ["cmake", "-S", tests.parent / "qgen", "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release"]
for key in ("VENV", "ESP386_CACHE"):
    if os.getenv(key):
        configure.append(f"-D{key}={os.environ[key]}")
lisa = ["cmake", "-S", tests.parent / "lisa", "-B", build / "lisa", "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release"]
(build / "no-software").mkdir(exist_ok=True)
runtime = ["cmake", "-S", tests.parent / "emulator/arm64", "-B", build / "runtime", "-G", "Ninja",
           f"-DEMULATOR_SOFTWARE={build / 'no-software'}"]
if not gate("build", 65, configure, ["cmake", "--build", build, "--target", "all"],
            lisa, ["cmake", "--build", build / "lisa", "--target", "lisa-cli"],
            runtime, ["cmake", "--build", build / "runtime", "--target", "le-patch", "glue", "late", "random-programs"]):
    sys.exit(1)
gate("corpus", 5, [*python, tests / "check-corpus.py", *(["--focused"] if focused else [])],
     [*python, tests / "check-pklite.py"])
gate("runtime", 5, [*python, tests / "check-runtime.py"])
gate("formal", 5, ["bash", tests / "formal.sh"])
gate("formal-rep", 5, ["bash", tests / "formal.sh", "rep"])
for name in ("reader", "semantics", "host", "rv32", "linked"):
    gate(name, 5, [*python, tests / f"verify-{name}.py", build])

if args.ratios:
    if gate("ratios", 20, [*python, tests / "ratio/check.py", "ratios", args.ratios, build]):
        for line in (logs / "ratios.log").read_text().splitlines():
            if " RV/x86 " in line:
                record(line)
else:
    record("Private ratios excluded. Supply --ratios INPUTS to check them.")
gate("segments", 5, *([build / f"frinc/cle/{check}", build / "frinc/cle/clets", qemu / "build/qgen", tests / f"{check}.ir"]
                      for check in ("qgen-ne", "qgen-le", "qgen-flat", "qgen-dos")))
gate("le-patch", 5, [build / "runtime/le-patch", build / "frinc/cle/clets", qemu / "build/qgen", build / "lisa/lisa",
                     build / "frinc/frinc"])
gate("fold", 5, [build / "frinc/fold"])
glue = [build / "runtime/glue", build / "frinc/cle/clets", qemu / "build/qgen", build / "frinc/frinc"]
gate("glue", 5, glue)
gate("glue-timer", 5, [*glue, "timer"])
gate("output", 5, [*python, tests / "check-output.py", build])
gate("late", 5, [*python, tests / "check-late.py", build, "2000"])
gate("random", 5, [*python, tests / "check-random.py", build, "30"])
record(next((line for line in (logs / "random.log").read_text().splitlines() if line.startswith("seed ")), "No seed."))
if focused:
    record("Excluded by focused scope: translate-real-programs.")
else:
    media = root / "software"
    inputs = [media / name for name in runpy.run_path(str(tests / "check-corpus.py"))["table"]("Translation media")]
    gate("translate-real-programs", 5, [*python, tests / "check-qgen.py", "--clets", build / "frinc/cle/clets",
                                        "--frinc", build / "frinc/frinc", "--qgen", qemu / "build/qgen",
                                        "--lisa", build / "lisa/lisa",
                                        "--emit", qemu / "build/qgen-emit", "--out", build / "check",
                                        "--accepted", tests / "accepted.txt", *inputs])
elapsed = time.monotonic() - started
limit = 30 if focused else 300
status = 1 if any(outcome is not Outcome.PASSED for outcome in results) else 3 if elapsed > limit else 0
record(f"Mac {elapsed:.2f}s / {limit}s, exit {status}. P4 not run.")
sys.exit(status)
