import subprocess
import sys
import time
from pathlib import Path

bart = Path(__file__).resolve().parents[1]
build = Path(sys.argv[1]).resolve()
qemu = build / "_deps/qemu-src/build"
work = build / "host"
work.mkdir(exist_ok=True)
runtime = bart / "runtime"


def run(*args, **kwargs):
    return subprocess.run(args, cwd=work, timeout=30, check=True, **kwargs)


def compile_ir(name):
    (work / "aot_gen0.c").unlink(missing_ok=True)
    run(qemu / "qgen-emit", name, ".")
    run("cc", "-O2", "-I", runtime, "-I", ".", "aot_gen0.c", runtime / "aot_rt.c",
        Path(__file__).with_suffix(".c").resolve(), "-o", "check")


(work / "store.com").write_bytes(bytes.fromhex("00 d8 88 05 ff e2"))
for name in ("store.cle", "store.ir", "filled.ir"):
    (work / name).unlink(missing_ok=True)
run(build / "frinc/cle/clets", "store.com", "-o", "store.cle")
run(qemu / "qgen", "store.cle", "-o", "store.ir")
run(build / "lisa/lisa", "store.ir", "-o", "filled.ir", "--tier", "0", "--base", "0x2000")
ir = (work / "filled.ir").read_text()
if ir.count("insn 102 ") != 1:
    raise SystemExit("Missing store restart point")
(work / "bad.ir").write_text(ir.replace("insn 102 ", "insn 103 "))
compile_ir("bad.ir")
bad = subprocess.run(["./check"], cwd=work, capture_output=True, timeout=30)
if bad.returncode != 1 or b"IP=103/102" not in bad.stderr:
    raise SystemExit("Missed bad fault IP: " + bad.stderr.decode())
print("Caught wrong fault IP", bad.stderr.decode().strip(), flush=True)
compile_ir("filled.ir")
start = time.monotonic()
run("./check")
print(f"Host C replay including launch {time.monotonic() - start:.4f}s")
