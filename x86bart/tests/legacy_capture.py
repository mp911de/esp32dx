import hashlib
import os
import re
import runpy
import shlex
import shutil
import subprocess
import sys
from pathlib import Path


def inventory(folder, suffix):
    shift = 13 if suffix else 0
    gen = folder / ("gen" + suffix)
    starts = {
        f"{kind} {int(cs, 16) - shift:04x}:{int(ip, 16):04x}"
        for kind, cs, ip in map(str.split, (folder / f"seeds{suffix}.txt").read_text().splitlines())
        if kind in ("proc", "entry")
    }
    keys = re.findall(r"^E\(0x([0-9a-f]+),", (gen / "aot_tab.inc").read_text(), re.M)
    labels = [
        key
        for path in gen.glob("aot_gen*.c")
        for key in re.findall(r"^L([0-9a-f]{8}):", path.read_text(), re.M)
    ]

    def sites(values):
        return {f"{(int(k, 16) >> 16) - shift:04x}:{int(k, 16) & 65535:04x}" for k in values}

    return {"starts": starts, "entries": sites(keys), "blocks": sites(labels)}


def prepare(profile, floppy, subdir="."):
    if sys.argv[1:]:
        if len(sys.argv) != 4 or sys.argv[1] != "--compare":
            sys.exit(f"Usage: {Path(sys.argv[0]).name} [--compare FIRST SECOND]")
        first, second = (Path(arg) / subdir for arg in sys.argv[2:])
        if first.samefile(second):
            sys.exit("Supply two independent captures")
        reference = inventory(first, "")
        for folder, suffix in ((first, "2"), (second, ""), (second, "2")):
            for name, actual in inventory(folder, suffix).items():
                expected = reference[name]
                if not actual:
                    sys.exit(f"{folder}/gen{suffix} has no {name}")
                if actual != expected:
                    missing, extra = expected - actual, actual - expected
                    sys.exit(
                        f"{folder}/gen{suffix} {name}: missing {sorted(missing)[:3]}, extra {sorted(extra)[:3]}"
                    )
        print({name: len(values) for name, values in reference.items()})
        sys.exit(0)

    here = Path(__file__).resolve().parent
    corpus = runpy.run_path(str(here / "check-corpus.py"))
    media = corpus["MEDIA"]
    native = Path(os.environ["NATIVE"]).resolve()
    work = Path(os.environ["WORK"]).resolve()
    work.mkdir()
    pins = corpus["table"]("Local input media")
    for name in (floppy, "plain.img", "bios.bin", "vgabios.bin"):
        if hashlib.sha256((media / name).read_bytes()).hexdigest() != pins[name][1].strip("`"):
            sys.exit(f"Unexpected media: {name}")

    commands = subprocess.check_output(
        ["ninja", "-t", "commands", "esp386dx-native"], cwd=native, text=True
    ).splitlines()
    core = native / "_deps/tiny386-src"
    copy = work / "core"
    shutil.copytree(core, copy)
    header = copy / "fast/fast.h"
    source = header.read_text()
    patch = (here.parent / f"firmware-patches/{profile}-trace.diff").read_text()
    hook = patch.split("+#ifdef AOT_TRACE\n", 1)[1].split("+#endif", 1)[0]
    step = "void cpui386_step(CPUI386 *cpu, int stepcount)"
    call = "int ret = fast_exec(cpu, stepcount);"
    if source.count(step) != 1 or source.count(call) != 1:
        sys.exit("Review the current tiny386 step before tracing")
    source = source.replace(step, "".join(line[1:] for line in hook.splitlines(True)) + step)
    header.write_text(source.replace(call, "int ret = aot_trace(cpu, stepcount);"))
    (compile_fast,) = (c for c in commands if c.endswith("/fast/fast.c"))
    flags = shlex.split(compile_fast.replace(str(core), str(copy)))
    obj = work / "trace.o"
    subprocess.run(
        flags[: flags.index("-MD")] + ["-c", copy / "fast/fast.c", "-o", obj],
        cwd=native,
        check=True,
    )
    link = shlex.split(commands[-1].split(" && ")[1])
    runner = work / "nat/trace"
    runner.parent.mkdir()
    link[link.index("-o") + 1] = runner
    link.insert(link.index("-o"), obj)
    subprocess.run(link, cwd=native, check=True)
    return here, media, work, runner
