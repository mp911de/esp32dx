import re
import struct
import subprocess as s
from pathlib import Path

b = Path(__file__).parent.resolve()
tool = "riscv32-esp-elf-"
abi = (b / "abi.h").read_text().strip().split(", ")
if len(abi) > 16:
    raise SystemExit("The Runtime ABI table has 16 slots")


def sections(src, profile, insert):
    if not profile:
        return "*(.text .text.* .iram* .literal*)"
    table = (
        (src / "aot_tab.c").read_text().split("aot_range[AOT_FUNCS]")[1].split("};")[0]
    )
    starts = re.findall(r"\{(0x[0-9a-f]+),", table)
    functions = {int(pc, 16): i for i, pc in enumerate(starts)}
    runs = re.findall(r"RUNS ([0-9a-f]+) [0-9a-f]+ (\d+)", profile.read_text())
    if not runs:
        raise SystemExit("Profile has no RUNS records")
    order = [
        i
        for _, i in sorted(
            ((int(n), functions[int(pc, 16)]) for pc, n in runs), reverse=True
        )
    ]
    if insert:
        index, function = insert
        if not 0 <= index <= len(order) or not 0 <= function < len(starts):
            raise SystemExit("Invalid profile insertion")
        order.insert(index, function)
    hot = " ".join(f"*(.text.aot_f{i})" for i in order)
    return (
        f"*(.text) *(.text.aot_cc_all .text.aot_cc_c) {hot} *(.text.* .iram* .literal*)"
    )


def pack(d, src, generation, archive, flags, reverse, profile, insert):
    d = Path(d).resolve()
    d.mkdir(exist_ok=True, parents=True)
    if any(d.glob("aot_*.c.obj")):
        raise SystemExit("Use a fresh output directory")
    members = s.check_output([tool + "ar", "t", archive], text=True).splitlines()
    objects = [
        o
        for o in members
        if re.fullmatch(r"aot_(?:cold[0-9]+|hot[0-9]+|extra|rt|tab)\.c\.obj", o)
    ]
    if not objects:
        raise SystemExit("No translated objects")
    s.run([tool + "ar", "x", archive.resolve(), *objects], cwd=d, check=True)
    cfg = {
        k: int(v, 0)
        for k, v in re.findall(
            r"#define AOT_(\w+) (\w+)", (Path(src) / "aot_cfg.h").read_text()
        )
    }

    def cmd(*args):
        s.run([tool + args[0], *args[1:]], cwd=d, check=True)

    (d / "slot.ld").write_text(
        """SECTIONS {
 . = 0x4a000000;
 .header : { KEEP(*(.header)) }
 .text : { @text }
 .rodata : { *(.rodata .rodata.* .srodata .srodata.*) }
 .data : { *(.data .data.* .sdata .sdata.*) }
 .bss : { *(.bss .bss.* .sbss .sbss.* COMMON) }
 ASSERT(SIZEOF(.bss) == 0 && SIZEOF(.data) == 0, "writable data")
 ASSERT(. <= 0x4a300000, "slot overflow")
}""".replace("@text", sections(src, profile, insert))
    )
    nums = [cfg[k] for k in ["LO", "HI", "FUNCS", "HASH_N", "HASH_SHIFT", "SIGNATURE"]]
    head = [
        "0x54524142",
        "1",
        str(generation),
        *map(str, nums),
        "aot_hash",
        "aot_fn",
        "aot_range",
        "aot_segs",
        "aot_reloc",
        "aot_image",
        "0",
    ]
    asm = '.section .header,"a"\n.long ' + ",".join(head) + "\n.space 192\n.text\n"
    for i, name in enumerate(abi):
        asm += f".globl {name}\n{name}:\n lui t0,0x4a000\n lw t0,{64 + 4 * i}(t0)\n jr t0\n"
    (d / "bind.S").write_text(asm)
    order = sorted(objects)
    if cfg.get("SHARED_MEMORY") and not profile:
        units = [o for o in order if o.startswith(("aot_cold", "aot_hot"))]
        order.remove("aot_rt.c.obj")
        order.insert(order.index(units[len(units) // 2]), "aot_rt.c.obj")
    if reverse:
        order.reverse()
    cmd(
        "gcc",
        *[v for v in flags.read_text().splitlines() if v.startswith("-m")],
        "-nostdlib",
        "-Wl,-T,slot.ld,-Map,module.map,--gc-sections",
        "-o",
        "module.elf",
        "bind.S",
        *order,
        "-lgcc",
    )
    cmd("objcopy", "-O", "binary", "module.elf", "module.bin")
    blob = bytearray((d / "module.bin").read_bytes())
    _, _, ranges, segs, rel, image = [
        v - 0x4A000000 for v in struct.unpack_from("<6I", blob, 36)
    ]
    segments = sorted(set(struct.unpack_from(f"<{nums[2]}H", blob, segs)))
    if len(segments) > 51 and cfg.get("ENTRY_CS") in segments:
        segments = [cfg["ENTRY_CS"]]
    lo, hi = struct.unpack_from("<II", blob, ranges + nums[-1] * 8)
    hi &= 0x1FFFFF
    reloc = set()
    for off in range(rel, len(blob), 4):
        k = struct.unpack_from("<I", blob, off)[0] & 0x7FFFFFFF
        if k >= nums[1] - nums[0]:
            break
        reloc.update([k, k + 1])
    pos = next(
        i
        for i in range(lo - nums[0], hi - nums[0] - 15)
        if not reloc.intersection(range(i, i + 16))
        and len(set(blob[image + i : image + i + 16])) > 5
    )
    print(
        d,
        len(blob),
        len(segments),
        hex(lo),
        hex(hi),
        hex(pos),
        segments[:15],
        flush=True,
    )
    if len(segments) > 51 or nums[2] > 1024:
        raise SystemExit("Catalog limit exceeded")
    struct.pack_into(
        "<IH16s" + "H" * len(segments),
        blob,
        128,
        pos + nums[0],
        len(segments),
        blob[image + pos : image + pos + 16],
        *segments,
    )
    mode = cfg.get("MODE", 0)
    if mode not in (0, 1, 2, 4, 5, 6):
        raise ValueError("unknown module mode")
    if mode == 5:
        handoff = (src / "boot-handoff.bin").read_bytes()
        if len(segments) != 1 or len(handoff) not in (64, 70, 102):
            raise ValueError("invalid DOS bootstrap record")
        blob[152:152+len(handoff)] = handoff
    if mode == 2:
        if len(segments) != 1 or nums[1] - nums[0] > 65536:
            raise ValueError("NE module must describe one 16-bit code segment")
        for i in range(3):
            anchor = cfg[f"ANCHOR{i}"]
            if anchor > nums[1] - nums[0] - 16:
                raise ValueError("NE anchor outside image")
            struct.pack_into("<H", blob, 196 + i * 2, anchor)
            blob[202 + i * 16 : 218 + i * 16] = blob[
                image + anchor : image + anchor + 16
            ]
        struct.pack_into("<H", blob, 250, nums[1] - nums[0] - 1)
    struct.pack_into("<H", blob, 254, mode)
    struct.pack_into("<I", blob, 60, len(blob))
    (d / "module.bin").write_bytes(blob)


if __name__ == "__main__":
    import argparse

    parser = argparse.ArgumentParser()
    parser.add_argument("archive", type=Path)
    parser.add_argument("generated", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--flags", type=Path, required=True)
    parser.add_argument("--generation", type=int, default=1)
    parser.add_argument("--reverse", action="store_true")
    parser.add_argument("--profile", type=Path)
    parser.add_argument("--insert", type=int, nargs=2, metavar=("INDEX", "FUNCTION"))
    args = parser.parse_args()
    pack(
        args.output,
        args.generated,
        args.generation,
        args.archive,
        args.flags,
        args.reverse,
        args.profile,
        args.insert,
    )
