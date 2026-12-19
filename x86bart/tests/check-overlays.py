#!/usr/bin/env python3
import runpy
import shutil
import subprocess
import tempfile
from pathlib import Path

BART = Path(__file__).resolve().parent.parent
FIRMWARE = BART.parent / "firmware"


def cmake(folder, *arguments):
    folder.mkdir()
    result = subprocess.run(
        ["cmake", *arguments], cwd=folder, capture_output=True, text=True
    )
    if result.returncode:
        raise SystemExit(f"{folder.name}: {result.stderr}")


def main():
    patch_sources = runpy.run_path(str(BART / "modules/build.py"))["patch_sources"]
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        for profile in ("topbench-trace", "wolf-trace", "firmware"):
            cmake(
                root / profile,
                f"-DPROFILE={profile}",
                "-P",
                str(BART / "firmware-patches/prepare.cmake"),
            )
        script = root / "current.cmake"
        script.write_text(
            f'include("{FIRMWARE}/cmake/dependencies.cmake")\n'
            "esp386_dependency(tiny386)\n"
        )
        cmake(root / "current", "-P", str(script))
        variants = {
            "p4": (False, None),
            "mac": (True, None),
            "le-reference": (True, (0x80001000, 4096)),
        }
        for name, (mac, reference) in variants.items():
            tiny = root / name / "tiny"
            runtime = root / name / "runtime"
            shutil.copytree(root / "current/_deps/tiny386-src", tiny)
            shutil.copytree(BART / "runtime", runtime)
            (runtime / "aot_cfg.h").touch()
            patch_sources(tiny, runtime, mac, reference)
        for name in ("p4", "mac"):
            for timing in ((), ("-DI386_TIMING",)):
                smc(root / name, timing)
    print("3 historical profiles and 3 module build variants apply")


def smc(prepared, timing):
    program = prepared / "smc-notify"
    subprocess.run(
        [
            "clang",
            "-O1",
            "-w",
            "-std=gnu17",
            "-Wl,-export_dynamic",
            "-Wl,-dead_strip",
            "-DUSE_FAST",
            "-DBPP=16",
            "-DNATIVE_PROGRAMS",
            "-DAOT_KEEP_CHECK",
            "-DAOT_V86",
            *timing,
            f'-DBART_LE_VERIFIER="{BART / "modules/p4/le_verify.py"}"',
            f"-I{prepared / 'tiny'}",
            f"-I{prepared / 'runtime'}",
            f"-I{BART / 'modules'}",
            BART / "tests/smc-notify.c",
            BART / "tests/probe-machine.c",
            prepared / "runtime/aot_rt.c",
            "-o",
            program,
        ],
        check=True,
    )
    subprocess.run([program], check=True)


if __name__ == "__main__":
    main()
