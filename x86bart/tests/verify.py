import argparse
import fcntl
import os
import shlex
import subprocess
import sys
import tempfile
import time
from pathlib import Path

tests = Path(__file__).resolve().parent
root = tests.parents[1]
parser = argparse.ArgumentParser(description="Run x86bart Mac verification")
parser.add_argument("scope", nargs="?", choices=("focused", "full", "historical"), default="full")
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
python = [sys.executable, "-B"]
results = []


def record(line):
    print(line, flush=True)
    with (logs / "summary.txt").open("a") as summary:
        print(line, file=summary)


def gate(name, budget, *commands):
    path = logs / f"{name}.log"
    start = time.monotonic()
    with path.open("w") as stream:
        for command in commands:
            print(shlex.join(map(str, command)), file=stream, flush=True)
            status = subprocess.call(command, stdout=stream, stderr=subprocess.STDOUT, cwd=root)
            if status:
                break
    seconds = time.monotonic() - start
    state = "BLOCKED" if name == "emitter" and status == 2 else "FAIL" if status else "PASS"
    results.append(state)
    record(f"{state:7} {name:12} {seconds:6.2f}s / {budget}s")
    if status:
        print(path.read_text(errors="replace")[-1200:], flush=True)
    return not status


focused = args.scope == "focused"
record(f"Mac {args.scope}, build {build}")
configure = ["cmake", "-S", tests.parent / "qgen", "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release"]
for key in ("VENV", "ESP386_CACHE"):
    if os.getenv(key):
        configure.append(f"-D{key}={os.environ[key]}")
lisa = ["cmake", "-S", tests.parent / "lisa", "-B", build / "lisa", "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release"]
if not gate("build", 65, configure, ["cmake", "--build", build, "--target", "all", "cle-damage"],
            lisa, ["cmake", "--build", build / "lisa", "--target", "lisa-cli"]):
    sys.exit(1)
gate("corpus", 3, [*python, tests / "check-corpus.py", *(["--focused"] if focused else [])],
     [*python, tests / "check-pklite.py"])
gate("runtime", 2, [*python, tests / "check-runtime.py"])
gate("formal", 10, ["bash", tests / "formal.sh"])
for name, budget in (("reader", 2), ("semantics", 5), ("host", 2), ("rv32", 5), ("linked", 3)):
    gate(name, budget, [*python, tests / f"verify-{name}.py", build])

if args.ratios:
    if gate("ratios", 20, [*python, tests / "ratio/check.py", "ratios", args.ratios.resolve(), build]):
        for line in (logs / "ratios.log").read_text().splitlines():
            if " RV/x86 " in line:
                record(line)
else:
    record("Private ratios excluded. Supply --ratios INPUTS to check them.")
if focused:
    record("Excluded by focused scope: broad media translation and damage sweep.")
else:
    media = root / "software"
    inputs = sorted(p for p in media.glob("[!.]*"))
    if gate("translation", 145, [*python, tests / "check-qgen.py", "--clets", build / "frinc/cle/clets",
                                  "--frinc", build / "frinc/frinc", "--qgen", qemu / "build/qgen",
                                  "--bios", qemu / "pc-bios", "--lisa", build / "lisa/lisa",
                                  "--emit", qemu / "build/qgen-emit", "--out", build / "check",
                                  "--accepted", tests / "accepted.txt", *inputs, media / ".bart-corpus-v1"]):
        gate("damage", 25, [*python, tests / "verify-damage.py", build])
    else:
        record("Damage sweep blocked by failed translation.")
if args.scope == "historical":
    gate("emitter", 45, [*python, tests / "verify-emitter.py", build])
else:
    record("Historical parity excluded. Use historical for the separate 2,130-job claim.")
elapsed = time.monotonic() - started
limit = 30 if focused else 300
status = 1 if "FAIL" in results else 2 if "BLOCKED" in results else 3 if elapsed > limit else 0
record(f"Mac {elapsed:.2f}s / {limit}s, exit {status}. P4 not run.")
sys.exit(status)
