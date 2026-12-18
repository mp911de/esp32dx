import argparse
import json
import os
import shlex
import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent


def check(args):
    with (args.mac / "compile_commands.json").open() as source:
        commands = json.load(source)
    entry = next(row for row in commands if row["file"].endswith("/fast/fast.c"))
    original = shlex.split(entry["command"])
    flags = [
        flag
        for flag in original[: original.index("-o")]
        if flag.startswith("-D")
        and "=" not in flag
        and flag not in ("-DNDEBUG", "-DI386_ENABLE_FPU")
    ]
    with tempfile.TemporaryDirectory() as temporary:
        exe = Path(temporary) / args.probe
        subprocess.run(
            [
                "clang",
                "-O1",
                "-w",
                "-std=gnu17",
                "-Wl,-export_dynamic",
                "-Wl,-dead_strip",
                *flags,
                "-DAOT_KEEP_CHECK",
                "-DAOT_V86",
                "-DNATIVE_PROGRAMS",
                "-DAOT_COUNT",
                f'-DBART_LE_VERIFIER="{HERE.parent / "modules/p4/le_verify.py"}"',
                "-I" + str(args.prepared / "tiny"),
                "-I" + str(args.prepared / "runtime"),
                "-I" + str(HERE.parent / "modules"),
                HERE / (args.probe + ".c"),
                HERE / "probe-machine.c",
                args.prepared / "aot_rt.c.obj",
                "-o",
                exe,
            ],
            check=True,
        )
        subprocess.run(
            [exe, args.module],
            env=dict(os.environ, BART_LE_PUBLIC_KEY=str(args.public_key.resolve())),
            check=True,
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(
        description="Check signed DOS module instruction boundaries and x86 restart semantics."
    )
    parser.add_argument(
        "--prepared", required=True, type=Path, help="host output from modules/build.py"
    )
    parser.add_argument("--mac", required=True, type=Path, help="Mac compile database")
    parser.add_argument("--public-key", required=True, type=Path)
    parser.add_argument(
        "--probe",
        choices=("hma-kernel", "boot-slices", "boot-shadow", "boot-stores"),
        default="hma-kernel",
    )
    parser.add_argument("module", type=Path, help="signed module with its host .dylib")
    check(parser.parse_args())
