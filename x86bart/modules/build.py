import argparse
import json
import shlex
import shutil
import subprocess
from pathlib import Path


def patch_copy(directory, patch_file):
    with patch_file.open() as patch:
        subprocess.run(["patch", "-p1", "-F0"], cwd=directory, stdin=patch, check=True)


def build(options):
    here = Path(__file__).parent.resolve()
    base = (options.mac or options.p4).resolve()
    out = options.output.resolve()
    out.mkdir(parents=True)
    tiny = out / "tiny"
    runtime = out / "runtime"
    shutil.copytree(options.p4 / "_deps/tiny386-src", tiny)
    shutil.copytree(here.parent / "runtime", runtime)
    (runtime / "aot_cfg.h").touch()
    if options.linked:
        if not options.mac:
            raise SystemExit("Linked comparison requires --mac")
        generated, inputs = options.linked
        shutil.copy(generated / "aot_cfg.h", runtime)
    for prefix in ("0034", "0036"):
        patch_copy(tiny, next((here.parent / "firmware-patches").glob(prefix + "*")))
    patch_copy(tiny, here / "probes.diff")
    patch_copy(runtime, here / "runtime.diff")
    sources = ["pc.c", "i8257.c", "vga.c", "fast/fast.c", "aot_rt.c"]
    if options.historical:
        for prefix in ("0027", "0028", "0029"):
            patch_copy(tiny, next(options.historical.glob(prefix + "-*.patch")))
        shutil.copy(here / "scaler.h", runtime)
        patch_copy(runtime, here / "planar.diff")
        generator = out / "fmoplgen"
        subprocess.run(
            ["cc", "-DGENTABLE", tiny / "fmopl.c", "-o", generator, "-lm"], check=True
        )
        with (tiny / "fmopl.inc").open("w") as tables:
            subprocess.run([generator], stdout=tables, check=True)
        sources.extend(["fmopl.c", "adlib.c"])
    rows = json.loads((base / "compile_commands.json").read_text())
    objects = []
    for source in sources:
        original = "fast/fast.c" if source == "aot_rt.c" else source
        row = next(r for r in rows if r["file"].endswith("tiny386-src/" + original))
        flags = shlex.split(
            row["command"].replace(str(base / "_deps/tiny386-src"), str(tiny))
        )
        obj = out / Path(flags[flags.index("-o") + 1]).name
        if source == "aot_rt.c":
            obj = out / "aot_rt.c.obj"
        objects.append(obj)
        flags = flags[: flags.index("-o")] + [
            "-I" + str(runtime),
            "-I" + str(here),
            "-DAOT_KEEP_CHECK",
            "-DAOT_V86",
            "-DNATIVE_PROGRAMS",
            "-o",
            str(obj),
            "-c",
            str((runtime if source == "aot_rt.c" else tiny) / source),
        ]
        flags.extend(["-std=gnu17", "-w", "-UI386_TIMING"] if options.mac else ["-g0"])
        if options.verify and options.mac:
            flags.append("-DAOT_VERIFY")
        if options.linked:
            flags.append("-DBART_LINKED")
        subprocess.run(flags, cwd=base, check=True)

    lib = out / "libmachine.a"
    shutil.copy(
        base
        / (
            "native/libtiny386_fast.a"
            if options.mac
            else "esp-idf/machine/libmachine.a"
        ),
        lib,
    )
    ar = "ar" if options.mac else "riscv32-esp-elf-ar"
    subprocess.run([ar, "rcs", lib, *objects], check=True)
    if not options.mac:
        return
    cmd = subprocess.check_output(
        [options.ninja, "-t", "commands", "esp386dx-native"], cwd=base, text=True
    ).splitlines()[-1]
    link = shlex.split(cmd.split(" && ")[1])
    link[link.index("-o") + 1] = str(out / "esp386dx")
    link = [str(lib) if a.endswith("libtiny386_fast.a") else a for a in link]
    i = link.index("native/libinput.a")
    link[i : i + 1] = [
        r["command"].split(" -o ")[1].split()[0]
        for r in rows
        if "CMakeFiles/input.dir/" in r["command"]
    ]
    for i, item in enumerate(link):
        if not item.endswith(".c.o"):
            continue
        row = next(r for r in rows if item in r["command"])
        cc = shlex.split(row["command"])
        link[i] = str(out / Path(item).name)
        cc[cc.index("-o") + 1] = link[i]
        subprocess.run(cc, cwd=base, check=True)
    if options.linked:
        link.extend(p for p in inputs.resolve().glob("aot_*.o") if p.name != "aot_rt.o")
    subprocess.run([*link, "-Wl,-export_dynamic"], cwd=base, check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("p4", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--mac", type=Path)
    parser.add_argument("--historical", type=Path)
    parser.add_argument(
        "--linked", type=Path, nargs=2, metavar=("GENERATED", "OBJECTS")
    )
    parser.add_argument("--verify", action="store_true")
    parser.add_argument("--ninja", default="ninja")
    build(parser.parse_args())
