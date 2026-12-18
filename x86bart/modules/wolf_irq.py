import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path


def generate(wolf, out):
    tools = Path(__file__).resolve().parents[1] / "tools"
    trace = out / "run/t1/trace.txt"
    trace.parent.mkdir(parents=True)
    shutil.copy(wolf / "run/t1/trace.txt", trace)
    shutil.copy(wolf / "wolf.rel", out)
    pcs = [
        int(pc, 16) - 0x2AD90
        for pc, seg, _, _ in map(str.split, trace.read_text().splitlines())
        if seg == "2ad9" and int(pc, 16) >= 0x2AE25
    ]
    if not pcs or pcs[0] != 0x95:
        raise SystemExit("Missing IRQ entry in trace")
    for suffix, delta in [("", 0), ("2", 13)]:
        gen = out / "g" / ("gen" + suffix)
        gen.mkdir(parents=True)
        seed = gen.parent / ("seeds" + suffix + ".txt")
        shutil.copy(wolf / "g" / seed.name, seed)
        with seed.open("a") as f:
            for ip in pcs:
                print(
                    "proc" if ip == 0x95 else "entry",
                    f"{0x2AD9 + delta:x}",
                    f"{ip:x}",
                    file=f,
                )
        mem = gen.parent / ("mem" + (suffix or "1") + ".bin")
        shutil.copy(wolf / "g" / mem.name, mem)
        with gen.with_suffix(".log").open("w") as log:
            subprocess.run(
                [
                    wolf / "qgen/gen",
                    "-accel",
                    "tcg",
                    "-M",
                    "isapc",
                    "-cpu",
                    "486",
                    "-L",
                    wolf.parent / "aot/qemu/pc-bios",
                    "-display",
                    "none",
                    "-S",
                    "-nodefaults",
                ],
                cwd=gen.parent,
                env=dict(
                    os.environ, AOT_MEM=str(mem), AOT_LIST=str(seed), AOT_OUT=str(gen)
                ),
                stdout=log,
                stderr=subprocess.STDOUT,
                check=True,
            )
    subprocess.run(
        [sys.executable, tools / "merge.py"],
        env=dict(os.environ, WORK=str(out)),
        check=True,
    )
    subprocess.run([sys.executable, tools / "glue.py", out / "out"], check=True)


def extend(src, out):
    dest = out / "generated"
    shutil.copytree(src, dest)
    old = (src / "aot_tab.c").read_text()
    new = (out / "out/aot_tab.c").read_text()
    if old.split("aot_reloc[]")[1] != new.split("aot_reloc[]")[1]:
        raise SystemExit("Different image guards")

    def ranges(text):
        return re.findall(r"\{0x[0-9a-f]+,0x[0-9a-f]+\}", text)

    spans = ranges(old)
    added = []
    remap = {}
    for i, span in enumerate(ranges(new)):
        if span not in spans:
            added.append(i)
            spans.append(span)
        remap[i] = spans.index(span)
    if added != [439, 469] or len(spans) != 559 or len(set(remap.values())) != 559:
        raise SystemExit("Unexpected Wolf function layout")
    cfg = (src / "aot_cfg.h").read_text()
    extra = '#include "aot_gen.h"\n'
    for i, name in zip(added, ["aot_cold9.c", "aot_hot1.c"]):
        code = (
            (out / "out" / name)
            .read_text()
            .split(f"u32 aot_f{i}(")[1]
            .split("u32 aot_f")[0]
        )
        code = re.sub(
            r"(CHAIN\(0x[0-9a-f]+, )(\d+)", lambda m: m[1] + str(remap[int(m[2])]), code
        )
        extra += f"u32 aot_f{remap[i]}(" + code + "\n"
        cfg += f"u32 aot_f{remap[i]}(AotState *, u32);\n"
    slots = re.findall(r"\{[^{}]+\}", old.split("};")[0])
    entries = re.findall(
        r"E\((0x[0-9a-f]+), (\d+), (\d+)\)", (out / "g/gen/aot_tab.inc").read_text()
    )
    if len(slots) != 8192 or len(entries) != 3448:
        raise SystemExit("Unexpected Wolf dispatch table")
    segments = {}
    for key, f, label in entries:
        k = int(key, 16)
        i = int(f)
        entry = f"{{{hex(k)},{remap[i]},{label}}}"
        h = ((k * 0x9E3779B1) & 0xFFFFFFFF) >> 19
        while slots[h] != "{0}" and not slots[h].startswith("{" + hex(k) + ","):
            h = (h + 1) % 8192
        if i not in added and slots[h] != entry:
            raise SystemExit("Existing dispatch changed")
        slots[h] = entry
        segments[i] = k >> 16
    old = (
        old[: old.index("= {") + 3] + "\n" + ",\n".join(slots) + old[old.index("};") :]
    )
    for field, values in [
        ("aot_fn", [f"aot_f{remap[i]}" for i in added]),
        ("aot_range", spans[-2:]),
        ("aot_segs", [hex(segments[i]) for i in added]),
    ]:
        pos = old.index("};", old.index(field + "[AOT_FUNCS]"))
        old = old[:pos] + ",".join(values) + "," + old[pos:]
    (dest / "aot_extra.c").write_text(extra)
    (dest / "aot_cfg.h").write_text(
        cfg.replace("AOT_FUNCS 557", "AOT_FUNCS 559").replace(
            "AOT_ENTRIES 3269", "AOT_ENTRIES 3448"
        )
    )
    (dest / "aot_tab.c").write_text(old)
    return dest


def compile_delta(src, archive, out, flags, names=("aot_extra.c", "aot_tab.c")):
    target = out / "wolf.a"
    shutil.copy(archive, target)
    objects = []
    for name in names:
        obj = out / (name + ".obj")
        subprocess.run(
            [
                "riscv32-esp-elf-gcc",
                "@" + str(flags),
                "-ffunction-sections",
                "-fdata-sections",
                "-O2",
                "-fno-jump-tables",
                "-fno-tree-switch-conversion",
                "-std=gnu23",
                "-fzero-init-padding-bits=all",
                "-fno-malloc-dce",
                "-w",
                "-fno-strict-aliasing",
                "-c",
                src / name,
                "-o",
                obj,
            ],
            check=True,
        )
        objects.append(obj)
    subprocess.run(["riscv32-esp-elf-ar", "rcs", target, *objects], check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("night", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--flags", type=Path, required=True)
    args = parser.parse_args()
    generate(args.night.resolve().parent / "wolfaot", args.output.resolve())
    src = extend(args.night / "src/wolfaot", args.output)
    compile_delta(
        src,
        args.night / "wfw-wolfaot/build/wolfaot/esp-idf/machine/libmachine.a",
        args.output,
        args.flags,
    )
