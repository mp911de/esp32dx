import shutil
import statistics
import subprocess
import sys
import time
from pathlib import Path

bart = Path(__file__).resolve().parents[1]
build = Path(sys.argv[1]).resolve()
qemu = build / "_deps/qemu-src/build"
work = build / "rv32"
work.mkdir(exist_ok=True)
gcc = shutil.which("riscv32-esp-elf-gcc")
if not gcc:
    gcc = max((Path.home() / ".espressif/tools/riscv32-esp-elf").glob("*/*/bin/riscv32-esp-elf-gcc"), default=None)
if not gcc:
    raise SystemExit("Missing riscv32-esp-elf-gcc")


def run(*args, **kwargs):
    return subprocess.run(args, cwd=work, check=True, timeout=30, **kwargs)


(work / "regs.com").write_bytes(bytes.fromhex("88 cc 8d 48 25 ff e2"))
includes = ["-I", bart / "runtime", "-I", "."]
run(gcc, "--version")
samples = []
code = None
for _ in range(5):
    for name in ("regs.cle", "regs.ir", "filled.ir", "aot_gen0.c", "aot_cfg.h", "regs.elf", "regs.bin"):
        (work / name).unlink(missing_ok=True)
    start = time.monotonic()
    run(build / "frinc/cle/clets", "regs.com", "-o", "regs.cle")
    run(qemu / "qgen", "regs.cle", "-o", "regs.ir")
    run(build / "lisa/lisa", "regs.ir", "-o", "filled.ir", "--tier", "0", "--base", "0x2000")
    run(qemu / "qgen-emit", "filled.ir", ".")
    run(gcc, "-march=rv32i", "-mabi=ilp32", "-Os", "-nostdlib", *includes,
        "-Wl,-Ttext=0x4a000000,-e,aot_f0", "aot_gen0.c", "-o", "regs.elf")
    run(Path(gcc).with_name("riscv32-esp-elf-objcopy"), "-O", "binary", "-j", ".text", "regs.elf", "regs.bin")
    samples.append(time.monotonic() - start)
    binary = (work / "regs.bin").read_bytes()
    if code is not None and binary != code:
        raise SystemExit("RV32 text changed between builds")
    code = bytearray(binary)
print(f"COM to RV32 text, 5 runs, median {statistics.median(samples):.4f}s, range {min(samples):.4f} to {max(samples):.4f}s")
runner = (bart / "modules/rv32.h").read_text()
if runner.count("pc = next;") != 1:
    raise SystemExit("Missing RV32I retirement point")
(work / "counted.h").write_text(runner.replace("pc = next;", "retired++; pc = next;"))
run("cc", "-O2", *includes, Path(__file__).with_suffix(".c").resolve(), "aot_gen0.c", "-o", "check")
start = time.monotonic()
run("./check", input=code)
print(f"Host and RV32I replay including launch {time.monotonic() - start:.4f}s")
for offset in range(0, len(code), 4):
    insn = int.from_bytes(code[offset : offset + 4], "little")
    if insn & 0xFE007FFF == 0x2023:
        code[offset : offset + 4] = (0x13).to_bytes(4, "little")
        break
else:
    raise SystemExit("No state write at offset zero to remove")
bad = subprocess.run(["./check"], check=False, cwd=work, input=code, capture_output=True, timeout=30)
if bad.returncode != 1 or b"state+0 " not in bad.stderr:
    raise SystemExit("Missing EAX store did not cause an EAX mismatch")
print("Detected missing EAX store", bad.stderr.decode().strip())

objcopy = Path(gcc).with_name("riscv32-esp-elf-objcopy")
run(gcc, "-march=rv32imafc_zicsr_zifencei", "-mabi=ilp32f", "-nostdlib", "-Wl,-Ttext=0x4a000000,-e,start,--no-relax",
    Path(__file__).with_name("verify-compact.S").resolve(), "-o", "compact.elf")
run(objcopy, "-O", "binary", "-j", ".text", "compact.elf", "compact.bin")
code = bytearray((work / "compact.bin").read_bytes())
run("./check", "compact", input=code)
at = code.find((0x9F75).to_bytes(2, "little"))
if at < 0:
    raise SystemExit("Missing c.not a4")
code[at : at + 2] = (0x9F61).to_bytes(2, "little")
bad = subprocess.run(["./check", "compact"], check=False, cwd=work, input=code, capture_output=True, timeout=30)
if bad.returncode != 1 or b"check 7 " not in bad.stderr:
    raise SystemExit("A wrong compact instruction was not detected")
print("Detected wrong compact instruction", bad.stderr.decode().strip())
