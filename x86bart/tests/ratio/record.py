import argparse
import fcntl
import os
import re
import runpy
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory

import modules
from check import measure, replayer
from population import GAMES, MARKERS, PROGRAMS

PERIOD = {"WOLF3D": 200, "TOPBENCH": 160, "CHKDSK": 4, "FC": 30, "MEM": 1}


def header():
    text = (modules.RUNTIME / "aot_gen.h").read_text()
    text = re.sub(
        r"^#define (LDW?|ST)(8|16|32)\(", r"#define RAW\1\2(", text, flags=re.MULTILINE
    )
    text += "\nextern int active; void hit(u32);\n"
    for kind in ("LD", "LDW", "ST"):
        for bits in (8, 16, 32):
            op = f"{kind}{bits}"
            tag = (0x80000000 if kind == "ST" else 0x40000000) | ((bits // 8) << 24)
            log = f"if(active){{hit({tag}u | rec_addr);hit(rec_val);}}"
            if kind == "ST":
                text += f"#define {op}(a,v) do{{u32 rec_addr=(a), rec_val=(v); RAW{op}(rec_addr,rec_val); {log}}}while(0)\n"
            else:
                text += f"#define {op}(a) ({{u32 rec_addr=(a), rec_val=RAW{op}(rec_addr); {log} rec_val;}})\n"
    services = (modules.BART / "modules/services.h").read_text().strip().split(", ")
    for index, count in ((0, 2), (1, 2), (11, 4), (12, 6), (13, 10), (14, 5)):
        args = "ABCDEFGHIJ"[:count]
        params = ",".join(["P", *args])
        fn = services[index]
        values = "".join(f"hit({arg});" for arg in args[:8])
        if index == 13:
            values += "hit(*(I));hit(*(J));"
        text += (
            f"#define {fn}({params}) ({{u32 rec_result={fn}({params});"
            f"if(active){{hit(0x20000000|{index});hit(rec_result);hit((P)->done);{values}}}rec_result;}})\n"
        )
    return text


def marked(source):
    for line in source.read_text().splitlines(keepends=True):
        match = MARKERS.search(line)
        if match and match[1]:
            cs, ip = int(match[1], 16) * 16, int(match[2], 16)
        elif match:
            pc = cs + (ip if match[4] else int(match[3] or match[5], 16))
            condition = "active"
            if "NATIVE_STI(" in line:
                condition += " && !*s->irq && !s->vm"
            elif "NATIVE_POPF(" in line or "NATIVE_IRET_AT(" in line:
                condition += " && !s->vm"
            elif "NATIVE_INT(" in line:
                condition += " && s->idt0"
            yield f"    if({condition}) hit({pc});\n"
        yield line


def probe(built, temp):
    src = built / "src"
    cfg = src / "aot_cfg.h"
    shutil.copyfile(cfg, temp / cfg.name)
    shutil.copyfile(modules.RUNTIME / "aot_rt.c", temp / "aot_rt.c")
    (temp / "aot_gen.h").write_text(header())
    for source in src.glob("aot_*[0-9].c"):
        (temp / source.name).write_text("".join(marked(source)))
    table = (src / "aot_tab.c").read_text()
    (temp / "aot_tab.c").write_text(table.replace("aot_fn[", "aot_fn_native["))
    count = int(re.search(r"#define AOT_FUNCS (\d+)", cfg.read_text())[1])
    (temp / "aot_extra.c").write_text(
        Path(__file__).with_suffix(".c").read_text()
        + "extern AotFn *const aot_fn_native[];\n"
        + "".join(
            f"static u32 w{i}(AotState *s,u32 l){{return emu_call({i},aot_fn_native[{i}],s,l);}}\n"
            for i in range(count)
        )
        + "AotFn *const aot_fn[]={"
        + ",".join(f"w{i}" for i in range(count))
        + "};\n"
    )
    module = built / "mod/module.bin"
    binary = temp / "btrace.bin"
    subprocess.run(
        [*modules.PYTHON, modules.BART / "modules/host.py", temp, module, binary],
        check=True,
    )
    binary.write_bytes(
        runpy.run_path(str(modules.TOOLS / "seal.py"))["seal"](module.read_bytes())
    )
    return temp / "btrace.bin.dylib"


def boot(folder, temp, rom, lib):
    name = folder.name
    native = "native=R/'firmware/build/bart-fix/native'"
    script = (folder / "boot.py").read_text()
    if script.count(native) != 1:
        raise ValueError(f"{name}: unknown workload ROM binding")
    workload = temp / "boot.py"
    workload.write_text(script.replace(native, f"native=Path({str(rom)!r})"))
    host = folder.parents[1] / "baseline/bsf-host/esp386dx"
    run = temp / "run"
    status = subprocess.check_output(
        [sys.executable, "-B", workload, name, host, lib, run],
        env=dict(os.environ, EVERY=str(PERIOD[name])),
        text=True,
    )
    if not status.startswith(f"{name} exit 0 "):
        raise ValueError(f"{name}: boot failed, {status.strip()}")
    log = (run / "log").read_text(errors="replace")
    if name == "TOPBENCH":
        active = "Iteration #" in (run / "end.ppm.txt").read_text()
    elif name == "WOLF3D":
        active = re.search(r"\bflips=[1-9]", log)
    else:
        active = "MATCH: ALL-RETURNED" in log
    if (
        not active
        or not log.count("BART active")
        or (name in GAMES and "RUN completed:" not in log)
    ):
        raise ValueError(f"{name}: workload did not complete")
    return run, log


def record(folder, dest, rom, work):
    name = folder.name
    dest.mkdir()
    for item in ("decoded", "fresh", "boot.py"):
        (dest / item).symlink_to(folder / item)
    with TemporaryDirectory(dir=work) as scratch:
        temp = Path(scratch)
        lib = probe(work / "modules" / name, temp)
        run, log = boot(folder, temp, rom, lib)
        for i in range(5):
            out = dest / f"take{i}"
            out.mkdir()
            prefix = f"SEED{i} "
            lines = [
                line.removeprefix(prefix)
                for line in log.splitlines()
                if not line.startswith("SEED") or line.startswith(prefix)
            ]
            if sum(line.startswith("TRACE calls ") for line in lines) != log.count(
                "BART active"
            ):
                raise ValueError(f"{name} take{i}: missing recording session")
            (out / "log").write_text("\n".join(lines) + "\n")
            shutil.move(run / f"trace{i}", out / "trace")
    rv, x86, _, _, _, seen, calls, ran = measure(dest, work)
    print(
        f"{name}: {calls} samples, {len(ran)} sites, {seen} executed bytes, {rv}/{x86} RV/x86",
        flush=True,
    )


def main():
    parser = argparse.ArgumentParser(
        description="Recover the five private ratio workloads and replay every sampled call."
    )
    for arg in ("inputs", "mac", "rom", "output"):
        parser.add_argument(arg, type=Path)
    parser.add_argument("--work", type=Path)
    args = parser.parse_args()
    inputs, output, rom = (
        args.inputs.resolve(),
        args.output.absolute(),
        args.rom.resolve(),
    )
    work = (args.work or output.with_name(output.name + "-gate")).resolve()
    if output.exists() or output.is_symlink():
        parser.error("output must be new")
    if not all((rom / name).is_file() for name in ("bios.bin", "vgabios.bin")):
        parser.error("ROM directory must contain bios.bin and vgabios.bin")
    print(
        "Claim: each private workload completes and all sampled calls replay on the linked module.",
        flush=True,
    )
    work.mkdir(parents=True, exist_ok=True)
    with (
        (work / "lock").open("a") as lock,
        TemporaryDirectory(dir=output.parent) as tmp,
    ):
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        modules.build(inputs, work / "modules", args.mac)
        replayer(work)
        stage = Path(tmp)
        (stage / "flags").symlink_to(inputs / "flags")
        with ThreadPoolExecutor(len(PROGRAMS)) as pool:
            list(pool.map(lambda n: record(inputs / n, stage / n, rom, work), PROGRAMS))
        stage.rename(output)


if __name__ == "__main__":
    main()
