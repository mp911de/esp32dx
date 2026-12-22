#!/usr/bin/env python3
import runpy
import shutil
import subprocess
import tempfile
from pathlib import Path

BART = Path(__file__).resolve().parent.parent
FIRMWARE = BART.parent / "firmware"


def main():
    patch_sources = runpy.run_path(str(BART / "modules/build.py"))["patch_sources"]
    projects = sorted({p.parent.name for p in (FIRMWARE / "patches").glob("*/*.patch")})
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        script = root / "current.cmake"
        script.write_text(
            f'include("{FIRMWARE}/cmake/dependencies.cmake")\n'
            + "".join(f"esp386_dependency({name})\n" for name in projects)
        )
        subprocess.run(["cmake", "-P", script], cwd=root, check=True)
        tiny = root / "_deps/tiny386-src"
        runtime = root / "runtime"
        shutil.copytree(BART / "runtime", runtime)
        (runtime / "aot_cfg.h").touch()
        patch_sources(tiny, runtime, mac=False, le_reference=None)
        smc(root, tiny, runtime)


def smc(root, tiny, runtime):
    program = root / "smc-notify"
    subprocess.run(
        [
            "/usr/bin/clang",
            "-O0",
            "-w",
            "-std=gnu17",
            "-Wl,-export_dynamic",
            "-Wl,-dead_strip",
            "-DUSE_FAST",
            "-DBPP=16",
            "-DNATIVE_PROGRAMS",
            "-DAOT_KEEP_CHECK",
            f'-DBART_FIRMWARE="{(BART.parent / "firmware/version.txt").read_text().strip()}"',
            f"-I{tiny}",
            f"-I{runtime}",
            f"-I{BART / 'modules'}",
            BART / "tests/smc-notify.c",
            BART / "tests/probe-machine.c",
            runtime / "aot_rt.c",
            "-o",
            program,
        ],
        check=True,
    )
    subprocess.run([program], check=True)


if __name__ == "__main__":
    main()
