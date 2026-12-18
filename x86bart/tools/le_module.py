import argparse
import struct
import subprocess
import tempfile
from pathlib import Path

from le import modules, mov32_source, register_loads

SLOT = 0x4A000000
PAGE = 4096


def witnesses(obj):
    data = obj.data
    holes = {i for f in obj.fixups for i in range(f.offset, f.offset + 4)}
    service = data.find(b"\xcd\x20")
    while service >= 0:
        holes.update(range(service, service + 6))
        service = data.find(b"\xcd\x20", service + 2)

    def find(start, end):
        for i in range(start, min(end, len(data)) - 15):
            if len(set(data[i : i + 16])) >= 11 and holes.isdisjoint(range(i, i + 16)):
                return i
        return None

    identity = [find(i * 1024 + 64, (i + 1) * 1024) for i in range(3)]
    if None in identity:
        identity = []
        start = 0
        for _ in range(3):
            off = find(start, PAGE)
            if off is None:
                raise ValueError(
                    "first page has insufficient relocation-free identity bytes"
                )
            identity.append(off)
            start = off + 16
    pages = []
    for pos in range(0, len(data), PAGE):
        end = min(pos + PAGE, len(data))
        center = (pos + end) // 2
        off = find(center, end)
        if off is None:
            off = find(pos, end)
        pages.append(0xFFFF if off is None else off - pos)
    return identity, pages


def cross_bindings(image, ordinal):
    obj = image.objects[ordinal - 1]
    result = {}
    for f in obj.fixups:
        off = f.offset - 1
        if not (
            off >= 0
            and 0xB8 <= obj.data[off] <= 0xBF
            and f.target != ordinal
            and not f.relative
        ):
            continue
        target = image.objects[f.target - 1]
        if not 0 <= f.addend < len(target.data):
            continue
        refs = sorted(
            (
                r
                for r in obj.fixups
                if r != f
                and r.target == f.target
                and not r.relative
                and 0 <= r.addend < len(target.data)
            ),
            key=lambda r: abs(r.offset - f.offset),
        )
        if len(refs) < 2:
            continue
        holes = {i for fix in target.fixups for i in range(fix.offset, fix.offset + 4)}
        for j in range(len(target.data) - 5):
            if target.data[j : j + 2] == b"\xcd\x20":
                holes.update(range(j, j + 6))
        keys = []
        for j in sorted(
            range(max(0, f.addend - 2048), min(len(target.data) - 15, f.addend + 2048)),
            key=lambda i: abs(i - f.addend),
        ):
            if (
                holes.isdisjoint(range(j, j + 16))
                and len(set(target.data[j : j + 16])) >= 11
                and all(abs(j - k) >= 16 for k in keys)
            ):
                keys.append(j)
                if len(keys) == 3:
                    break
        if len(keys) != 3:
            continue
        record = struct.pack(
            "<7I",
            off,
            f.addend,
            len(target.data),
            refs[0].offset,
            refs[0].addend,
            refs[1].offset,
            refs[1].addend,
        )
        result[off] = record + b"".join(
            struct.pack("<I16s", j, target.data[j : j + 16]) for j in keys
        )
    return result


def payload(source, member, ordinal, generation, prefix, *, loads=True):
    images = modules(source)
    if member not in images:
        raise ValueError("unknown W3 member")
    image = images[member]
    cross = cross_bindings(image, ordinal) if 1 <= ordinal <= len(image.objects) else {}
    program = mov32_source(image, ordinal, require_moves=True, cross=cross, carry=True, branches=True, loads=loads)
    obj = image.objects[ordinal - 1]
    if not 0 < generation <= 0xFFFFFFFF or len(obj.data) > 0xA0000:
        raise ValueError("generation or object outside supported range")
    anchors, pages = witnesses(obj)
    with tempfile.TemporaryDirectory() as tmp:
        cwd = Path(tmp)
        (cwd / "mov.c").write_text(program)
        (cwd / "slot.ld").write_text(
            "ENTRY(le_mov32) SECTIONS { . = 0x4a000100; .text : { *(.text*) } "
            ".rodata : { *(.rodata*) *(.srodata*) } "
            ".state : { *(.sbss*) *(.bss*) *(.sdata*) *(.data*) } "
            'ASSERT(SIZEOF(.state) == 0, "module has mutable state") '
            'ASSERT(le_mov32 == 0x4a000100, "entry moved") }\n'
        )
        subprocess.run(
            [
                prefix + "gcc",
                "-march=rv32im",
                "-mabi=ilp32",
                "-Os",
                "-fno-jump-tables",
                "-nostdlib",
                "-Wl,--build-id=none,-T,slot.ld",
                "mov.c",
                "-o",
                "mov.elf",
            ],
            cwd=cwd,
            check=True,
        )
        subprocess.run(
            [prefix + "objcopy", "-O", "binary", "mov.elf", "mov.bin"],
            cwd=cwd,
            check=True,
        )
        code = (cwd / "mov.bin").read_bytes()
    table = 256 + len(code)
    table += -table % 4
    cursor = table + 2 * len(pages)
    cross_offset = (cursor + 3) & ~3 if cross else 0
    guest = cross_offset + 88 * len(cross) if cross else cursor
    length = guest + len(obj.data)
    if length > 3 << 20:
        raise ValueError("payload exceeds executable slot")
    result = bytearray(length)
    struct.pack_into(
        "<16I",
        result,
        0,
        0x54524142,
        0x10004 if loads and any(register_loads(obj)) else 4,
        generation,
        0,
        len(obj.data),
        1,
        SLOT + 256,
        len(pages),
        SLOT + table,
        len(cross),
        SLOT + cross_offset if cross else 0,
        0,
        0,
        0,
        SLOT + guest,
        length,
    )
    struct.pack_into("<H", result, 132, 1)
    for i, pos in enumerate(anchors):
        struct.pack_into("<H16s", result, 152 + 18 * i, pos, obj.data[pos : pos + 16])
    struct.pack_into("<H", result, 254, 8)
    result[256 : 256 + len(code)] = code
    struct.pack_into(f"<{len(pages)}H", result, table, *pages)
    if cross:
        result[cross_offset:guest] = b"".join(cross[pos] for pos in sorted(cross))
    result[guest:] = obj.data
    return result


if __name__ == "__main__":
    cli = argparse.ArgumentParser()
    cli.add_argument("input", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--member", default="")
    cli.add_argument("--object", type=int, required=True)
    cli.add_argument("--generation", type=int, default=1)
    cli.add_argument("--prefix", default="riscv32-esp-elf-")
    cli.add_argument("--without-mov-rm32", action="store_true")
    args = cli.parse_args()
    args.output.write_bytes(
        payload(
            args.input.read_bytes(),
            args.member,
            args.object,
            args.generation,
            args.prefix,
            loads=not args.without_mov_rm32,
        )
    )
