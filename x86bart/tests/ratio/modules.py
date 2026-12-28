import os
import runpy
import shutil
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace

from population import GAMES, PROGRAMS, guest

BART = Path(__file__).resolve().parents[2]
RUNTIME = BART / "runtime"
PACK = BART / "modules/pack.py"
TOOLS = BART / "tools"
SOFTWARE = BART.parent / "software"
PYTHON = [sys.executable, "-B"]


def stale(target, dependencies):
    return not target.exists() or any(
        p.stat().st_mtime_ns > target.stat().st_mtime_ns for p in dependencies
    )


def generate_utility(fixture, out, qgen):
    base, image = guest(fixture)
    cle = (fixture / "fresh/input.cle").read_bytes()
    count = struct.unpack_from("<I", cle, 8)[0]
    offset = 16 + len(image)
    fixups = struct.unpack_from(f"<{count}I", cle, offset)
    entries = [
        (cs + 0x2000, ip)
        for ip, cs in struct.iter_unpack("<HH", cle[offset + 4 * count : -8])
    ]
    loaded = image, base, entries[0], fixups
    dos = runpy.run_path(str(TOOLS / "dosblocks.py"))
    code, rows, bounds, signature = dos["lower"](
        SimpleNamespace(qgen=qgen), out, loaded, entries[1:], 1024
    )
    config = (out / "code/aot_cfg.h").read_text()
    dos["write_unit"](out, RUNTIME, loaded, "", rows, bounds, signature, config)
    (out / "aot_cold0.c").write_text(code)


def generate(fixture, dest, qemu):
    fresh = fixture / "fresh"
    qgen = qemu / "build/qgen"
    name = fixture.name
    if name == "TOPBENCH":
        files = [
            "hot.txt",
            "bad.txt",
            "run/loop/mem.bin",
            "run/disk2/mem.bin",
            "run/loop/trace.txt",
            "run/menu/trace.txt",
        ]
        scripts = [
            SOFTWARE / "topbench/build.sh",
            SOFTWARE / "topbench/mkstarts.py",
            SOFTWARE / "topbench/mkreloc.py",
        ]
    elif name == "WOLF3D":
        files = [
            "wolf.rel",
            "run/t1/trace.txt",
            "g/mem1.bin",
            "g/mem2.bin",
            "g/seeds.txt",
            "g/seeds2.txt",
        ]
        scripts = [SOFTWARE / "wolf3d/translate.sh", SOFTWARE / "wolf3d/mkreloc.py", SOFTWARE / "wolf3d/fixup-iret.py"]
    else:
        files = ["input.cle"]
        scripts = [
            qgen.with_name("qgen-emit"),
            TOOLS / "dosblocks.py",
            Path(__file__).with_name("population.py"),
        ]
    src = dest / "src"
    src.mkdir(parents=True, exist_ok=True)
    manifest = dest / "sources"
    deps = [Path(__file__), qgen, *scripts, *(fresh / f for f in files)]
    if not stale(manifest, deps) and {f.name for f in src.iterdir()} == set(manifest.read_text().splitlines()):
        return
    with TemporaryDirectory(dir=dest) as tmp:
        stage = Path(tmp)
        out = stage / "out"
        if name in GAMES:
            for f in files:
                (stage / f).parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(fresh / f, stage / f)
            env = dict(
                os.environ, WORK=str(stage), QEMU=str(qemu), G="g", O="out", PF=""
            )
            subprocess.run(["bash", scripts[0]], env=env, check=True)
            if name == "WOLF3D":
                subprocess.run([*PYTHON, scripts[1]], env=env, check=True)
                subprocess.run([*PYTHON, scripts[2], out], env=env, check=True)
            ir = stage / ("g/gen" if name == "WOLF3D" else "gen") / "aot.ir"
        else:
            out.mkdir()
            generate_utility(fixture, out, qgen)
            ir = out / "code/program.ir"
        ir.replace(dest / "aot.ir")
        sources = [
            out / "aot_cfg.h",
            out / "aot_tab.c",
            *out.glob("aot_cold*.c"),
            *out.glob("aot_hot*.c"),
        ]
        for f in sources:
            target = src / f.name
            if not target.exists() or target.read_bytes() != f.read_bytes():
                f.replace(target)
        for f in src.glob("*.c"):
            if out / f.name not in sources:
                f.unlink()
        manifest.write_text("".join(f.name + "\n" for f in sources))


def build(inputs: Path, work: Path, mac: Path) -> None:
    inputs, work = inputs.resolve(), work.resolve()
    qemu = mac.resolve() / "_deps/qemu-src"
    flags = inputs / "flags"
    machine = [f for f in flags.read_text().splitlines() if f.startswith("-m")]
    gcc = Path(shutil.which("riscv32-esp-elf-gcc"))

    def compile_source(obj):
        src = obj.parent / "src"
        source = RUNTIME / "aot_rt.c" if obj.name == "aot_rt.c.obj" else src / obj.stem
        if not stale(
            obj,
            [
                source,
                RUNTIME / "aot_gen.h",
                src / "aot_cfg.h",
                flags,
                gcc,
                Path(__file__),
            ],
        ):
            return
        game = obj.parent.name in GAMES
        hot = source.name.startswith("aot_hot") or (game and source.name == "aot_rt.c")
        temp = obj.with_suffix(".tmp")
        subprocess.run(
            [
                gcc,
                *machine,
                "-O2" if hot else "-Os",
                "-g1",
                "-std=gnu17",
                "-ffunction-sections",
                "-fdata-sections",
                *(["-fno-strict-aliasing"] if game else []),
                "-I",
                src,
                "-I",
                RUNTIME,
                "-c",
                source,
                "-o",
                temp,
            ],
            check=True,
        )
        temp.replace(obj)

    with ThreadPoolExecutor(12) as pool:
        jobs = {
            name: pool.submit(generate, inputs / name, work / name, qemu)
            for name in PROGRAMS
        }
        builds = {}
        for name in reversed(PROGRAMS):
            jobs[name].result()
            dest = work / name
            sources = [RUNTIME / "aot_rt.c", *(dest / "src").glob("*.c")]
            objects = sorted(dest / (f.name + ".obj") for f in sources)
            builds[dest] = (
                objects,
                [pool.submit(compile_source, obj) for obj in objects],
            )
        for dest, (objects, tasks) in builds.items():
            for task in tasks:
                task.result()
            mod = dest / "mod"
            deps = [*objects, PACK, PACK.with_name("abi.h"), dest / "src"]
            if not any(stale(mod / f, deps) for f in ("module.bin", "module.elf")):
                continue
            with TemporaryDirectory(dir=dest) as tmp:
                archive = Path(tmp) / "lib.a"
                subprocess.run(
                    ["riscv32-esp-elf-ar", "rcsD", archive, *objects], check=True
                )
                subprocess.run(
                    [*PYTHON, PACK, archive, dest / "src", tmp, "--flags", flags],
                    check=True,
                )
                mod.mkdir(exist_ok=True)
                for f in ("module.elf", "module.bin"):
                    (Path(tmp) / f).replace(mod / f)
