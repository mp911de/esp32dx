import subprocess
import sys
import tempfile
from pathlib import Path

BART = Path(__file__).resolve().parents[1]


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
            BART / "modules/pack.py",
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


def sign(payload, key_dir, dest):
    with tempfile.NamedTemporaryFile(dir=dest.parent, delete=False) as temp:
        signed = Path(temp.name)
    try:
        subprocess.run(
            [
                sys.executable,
                "-B",
                BART / "modules/p4/sign.py",
                key_dir,
                payload,
                signed,
            ],
            check=True,
        )
        signed.replace(dest)
    finally:
        signed.unlink(missing_ok=True)


def publish(
    work, flags_file, key_dir, generation, dest, *, optimize=False, quiet=False
):
    payload = link(work, flags_file, generation, optimize=optimize, quiet=quiet)
    sign(payload, key_dir, dest)
