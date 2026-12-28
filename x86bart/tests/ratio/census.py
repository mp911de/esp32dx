import os
import re
import runpy
import shutil
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory

from modules import RUNTIME, TOOLS, stale
from population import DATA, PROGRAMS

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
MEDIA = ROOT / "software/.bart-corpus-v1"
DOS = {
    "CHKDSK": r"C:\DOS\CHKDSK.EXE C: /V",
    "FC": r"C:\DOS\FC.EXE /B C:\DOS\CHKDSK.EXE C:\DOS\MEM.EXE",
    "MEM": r"C:\DOS\MEM.EXE /C",
}
LIMIT = 12_000_000
CODE_BYTE = 1
DATA_BYTE = 2


def build_census_library(src, work):
    header = RUNTIME / "aot_gen.h"
    hook = work / "hook.h"
    config = src / "aot_cfg.h"
    wrappers = work / "wrappers.c"
    if stale(hook, [header, Path(__file__)]):
        text = header.read_text()
        if text.count("#define AOT_REP_STORE(") != 1:
            raise ValueError("review REP guard instrumentation")
        hook.write_text(
            text.replace("#define AOT_REP_STORE(", "#define REAL_REP_STORE(")
            + """
int census_write(int, AotState *, int, u32, u32, u32, u32);
#define aot_code_store(s,a,n) census_write(aot_code_store(s,a,n),s,0,a,0,1,n)
#define AOT_REP_STORE(s,b,d,n,w) census_write(REAL_REP_STORE(s,b,d,n,w),s,1,b,d,n,w)
"""
        )
    if stale(wrappers, [config, HERE / "census.c", Path(__file__)]):
        count = int(re.search(r"#define AOT_FUNCS (\d+)", config.read_text())[1])
        wrappers.write_text(
            (HERE / "census.c").read_text()
            + "extern AotFn *const aot_fn_native[];\n"
            + "".join(
                f"static u32 w{i}(AotState *s,u32 l){{return count_call(aot_fn_native[{i}],s,l);}}\n"
                for i in range(count)
            )
            + "AotFn *const aot_fn[]={"
            + ",".join(f"w{i}" for i in range(count))
            + "};\n"
        )

    def compile_one(source):
        obj = work / (source.name + ".o")
        if stale(obj, [source, hook, config]):
            tmp = obj.with_suffix(".tmp")
            rename = ["-Daot_fn=aot_fn_native"] if source.name == "aot_tab.c" else []
            subprocess.run(
                [
                    "clang",
                    "-O0",
                    "-std=gnu17",
                    "-w",
                    "-I",
                    src,
                    "-I",
                    RUNTIME,
                    "-include",
                    hook,
                    *rename,
                    "-c",
                    source,
                    "-o",
                    tmp,
                ],
                check=True,
            )
            tmp.replace(obj)
        return obj

    with ThreadPoolExecutor(4) as pool:
        objects = list(
            pool.map(
                compile_one, [wrappers, RUNTIME / "aot_rt.c", *sorted(src.glob("*.c"))]
            )
        )
    lib = work / "census.dylib"
    if stale(lib, [*objects, src]):
        subprocess.run(
            [
                "clang",
                "-dynamiclib",
                "-undefined",
                "dynamic_lookup",
                *objects,
                "-o",
                lib,
            ],
            check=True,
        )
    return lib


def collect(folder, work):
    name = folder.name
    work.mkdir(parents=True, exist_ok=True)
    host = folder.parents[1] / "baseline/bsf-host/esp386dx"
    image = (
        folder.parents[1] / "baseline/inputs/dos.img"
        if name in DOS
        else MEDIA / ("perf.img" if name == "TOPBENCH" else "plain.img")
    )
    fat = ROOT / "firmware/native/net-fat.py"
    built = work.parents[1] / "modules" / name
    module = built / "mod/module.bin"
    lib = build_census_library(built / "src", work)
    result = work / "sessions"
    deps = [
        lib,
        host,
        module,
        image,
        fat,
        MEDIA / "bios.bin",
        MEDIA / "vgabios.bin",
        folder / "decoded",
        HERE / "population.py",
    ]
    if not (work / "log").exists() or stale(
        result, [*deps, TOOLS / "seal.py", ROOT / "firmware/version.txt"]
    ):
        with TemporaryDirectory(dir=work) as tmp:
            d = Path(tmp)
            (d / "modules").mkdir()
            (d / "modules/bm.bin").write_bytes(
                runpy.run_path(str(TOOLS / "seal.py"))["seal"](module.read_bytes())
            )
            shutil.copyfile(lib, d / "modules/bm.bin.dylib")
            population = bytearray(1 << 20)
            for line in (folder / "decoded").read_text().splitlines():
                pc, size, *_ = line.split()
                start = int(pc, 16)
                population[start : start + int(size)] = bytes([CODE_BYTE]) * int(size)
            lo, hi = DATA.get(name, (0, 0))
            population[lo:hi] = bytes([DATA_BYTE]) * (hi - lo)
            (d / "population").write_bytes(population)
            args = [
                host,
                "--screenshot",
                "end.ppm",
                "--bios",
                MEDIA / "bios.bin",
                "--vga-bios",
                MEDIA / "vgabios.bin",
            ]
            if name == "TOPBENCH":
                shutil.copyfile(image, d / "perf.img")
                args += [
                    "--fpu",
                    "off",
                    "--floppy",
                    "perf.img",
                    "--boot",
                    "floppy",
                    "--after",
                    "A quick explanation",
                    "--key-events",
                    "1,-1",
                    "--after",
                    "A:\\>",
                    "--type",
                    "topbench -l\r",
                ]
            else:
                args += [
                    "--keyboard",
                    "de",
                    "--boot",
                    "disk",
                    "--disk",
                    "disk.img",
                    "--after-line",
                    "C:\\>",
                ]
                if name in DOS:
                    disk = runpy.run_path(str(fat))["Fat"](image.read_bytes())
                    command = DOS[name] + " > OUT.TXT\r\n"
                    disk.add(
                        "TRIAL.BAT",
                        (
                            "@ECHO OFF\r\n" + command * 2 + "ECHO ALL-RETURNED\r\n"
                        ).encode(),
                    )
                    (d / "disk.img").write_bytes(disk.data)
                    args += ["--type", "TRIAL\r", "--expect-line", "ALL-RETURNED"]
                else:
                    shutil.copyfile(image, d / "disk.img")
                    args += ["--type", "wolf3d tedlevel 0 normal nowait\r"]
            if name not in DOS:
                args += ["--expect-line", "A:\\>" if name == "TOPBENCH" else "C:\\>"]
            with (work / "log").open("w") as log:
                subprocess.run(
                    [*args, "--timeout", "120"],
                    cwd=d,
                    stdout=log,
                    stderr=subprocess.STDOUT,
                    env=dict(os.environ, CALL_LIMIT=str(0 if name in DOS else LIMIT)),
                    check=True,
                )
            (d / "sessions").replace(result)
    return totals(name, result, work / "log")


def totals(name, result, log):
    rows = [list(map(int, row.split())) for row in result.read_text().splitlines()]
    if not rows or len(rows) != log.read_text(errors="replace").count("BART active"):
        raise ValueError(f"{name}: missing census session")
    for row in rows:
        if (
            len(row) != 8
            or min(row) < 0
            or not 0 < row[1] <= row[0]
            or sum(row[2:]) > row[1]
        ):
            raise ValueError(f"{name}: invalid census")
    if name not in DOS and max(row[0] for row in rows) < LIMIT:
        raise ValueError(f"{name}: partial game census")
    return sum(row[1] for row in rows), sum(sum(row[2:]) for row in rows)


def run(inputs: Path, work: Path) -> dict[str, tuple[int, int]]:
    names = PROGRAMS
    with ThreadPoolExecutor(len(names)) as pool:
        return dict(
            zip(
                names,
                pool.map(
                    lambda n: collect(inputs.resolve() / n, work.resolve() / n), names
                ),
                strict=True,
            )
        )
