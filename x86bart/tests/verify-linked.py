import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from types import SimpleNamespace

bart = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(bart / "tools"))
import dosblocks

qemu = Path(sys.argv[1]).resolve() / "_deps/qemu-src"
tools = SimpleNamespace(qgen=qemu / "build/qgen")
if not shutil.which("riscv32-esp-elf-gcc"):
    gcc = max((Path.home() / ".espressif/tools/riscv32-esp-elf").glob("*/*/bin/riscv32-esp-elf-gcc"))
    os.environ["PATH"] = str(gcc.parent) + os.pathsep + os.environ["PATH"]


def link(work, flags_file, generation, *, optimize=False, quiet=False):
    flags = [opt for opt in flags_file.read_text().splitlines() if opt.startswith("-m")]
    if not flags:
        raise ValueError("expected RISC-V machine flags, one per line")
    objects = []
    for name in ("aot_tab.c", "aot_cold0.c", "aot_rt.c"):
        obj = name + ".obj"
        subprocess.run(
            [
                "riscv32-esp-elf-gcc",
                *flags,
                *(["-O2", "-fno-strict-aliasing"] if optimize else ["-Os"]),
                "-g0",
                "-std=gnu17",
                "-ffunction-sections",
                "-fdata-sections",
                "-c",
                name,
                "-o",
                obj,
            ],
            cwd=work,
            check=True,
        )
        objects.append(obj)
    archive = work / "libmachine.a"
    subprocess.run(
        ["riscv32-esp-elf-ar", "rcs", archive, *objects], cwd=work, check=True
    )
    subprocess.run(
        [
            sys.executable,
            "-B",
            bart / "modules/pack.py",
            archive,
            work,
            work / "module",
            "--flags",
            flags_file,
            "--generation",
            str(generation),
        ],
        stdout=subprocess.DEVNULL if quiet else None,
        check=True,
    )
    return work / "module/module.bin"


fixture = Path(__file__).resolve().with_suffix(".c")
image = bytes.fromhex("b83412 ff064002 bb0102 b90509 ba6644 eb03 bf7777 40 ffe2")
starts = [(0x2000, ip) for ip in (0x100, 0x112, 0x115)]
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    gen = work / "gen"
    code = dosblocks.generate(tools, gen, image, 0x20100, starts, 0, [], [starts[-1]])
    entries, bounds = dosblocks.tables(gen, 0x20100, len(image), 0)
    if len(bounds) != 2 or not any(key == 0x20000115 and label for key, _, label in entries):
        sys.exit("Expected a second function with a nonzero entry label at 2000:0115")
    config = (gen / "aot_cfg.h").read_text()
    dosblocks.write_unit(work, bart / "runtime", (image, 0x20100, starts[0], []),
                         "", entries, bounds, 0, config)
    (work / "aot_cold0.c").write_text(code)
    with (work / "aot_rt.c").open("a") as rt:
        rt.write(f'\n#include "{fixture}"\n')
    flags = work / "flags"
    flags.write_text("-march=rv32i\n-mabi=ilp32\n")
    binary = link(work, flags, 1, optimize=True)
    payload = bytearray(binary.read_bytes())
    nm = subprocess.check_output(["riscv32-esp-elf-nm", "-g", binary.with_suffix(".elf")], text=True)
    symbols = {name: int(addr, 16) for addr, kind, name in map(str.split, nm.splitlines())}
    offset = symbols["endpoints"] - 0x4A000000
    payload[64:128] = payload[offset:offset + 64]
    subprocess.run(["cc", "-O2", "-I", bart / "modules", fixture, "-o", work / "run"], check=True)
    result = subprocess.run([work / "run", str(symbols["verify"])], input=payload, check=False, timeout=5)
    sys.exit(result.returncode)
