import argparse
import itertools
import struct
from dataclasses import dataclass
from pathlib import Path


def span(data, start, size, end):
    if start < 0 or size < 0 or start + size > min(end, len(data)):
        raise ValueError("LE table or page outside member")
    return memoryview(data)[start : start + size]


def word(data, pos):
    return int.from_bytes(span(data, pos, 2, len(data)), "little")


def dword(data, pos):
    return int.from_bytes(span(data, pos, 4, len(data)), "little")


@dataclass(frozen=True)
class Fixup:
    offset: int
    target: int
    addend: int
    relative: bool


@dataclass(frozen=True)
class Object:
    base: int
    flags: int
    data: bytes
    fixups: tuple

    @property
    def code32(self):
        return bool(self.flags & 4 and self.flags & 0x2000)


@dataclass(frozen=True)
class LEImage:
    objects: tuple

    def relocated(self, ordinal, bases):
        if not 1 <= ordinal <= len(self.objects) or len(bases) != len(self.objects):
            raise ValueError("expected one base per object and a valid ordinal")
        if any(not 0 <= base <= 0xFFFFFFFF for base in bases):
            raise ValueError("LE object bases must be 32-bit addresses")
        obj = self.objects[ordinal - 1]
        data = bytearray(obj.data)
        for fix in obj.fixups:
            value = bases[fix.target - 1] + fix.addend
            if fix.relative:
                value -= bases[ordinal - 1] + fix.offset + 4
            struct.pack_into("<I", data, fix.offset, value & 0xFFFFFFFF)
        return bytes(data)


def page_fixups(records, page_start, count):
    pos = 0

    def take(size, *, signed=False):
        nonlocal pos
        value = int.from_bytes(
            span(records, pos, size, len(records)), "little", signed=signed
        )
        pos += size
        return value

    while pos < len(records):
        source, flags = take(1), take(1)
        if source not in {7, 8, 39, 40} or flags not in {0, 0x10}:
            raise ValueError(f"unsupported LE fixup {source:#x}/{flags:#x}")
        multiple = bool(source & 32)
        if multiple:
            n = take(1)
        else:
            offset = take(2, signed=True)
        target = take(1)
        if not 1 <= target <= count:
            raise ValueError("invalid LE fixup target object")
        addend = take(4 if flags else 2)
        offsets = [take(2, signed=True) for _ in range(n)] if multiple else [offset]
        for offset in offsets:
            if not -3 <= offset < 4096:
                raise ValueError("LE fixup source does not touch its page")
            yield Fixup(page_start + offset, target, addend, source & 15 == 8)


def load(data, pos, end, header_end=None):
    h = span(data, pos, (header_end or end) - pos, end)
    if bytes(h[:8]) != b"LE\0\0\0\0\0\0" or word(h, 8) not in {2, 3, 4}:
        raise ValueError("expected Intel LE module")
    count, pages = dword(h, 0x44), dword(h, 0x14)
    page_size, last_size = dword(h, 0x28), dword(h, 0x2C)
    if page_size != 4096 or last_size > page_size:
        raise ValueError("unsupported LE page size")
    objects = span(h, dword(h, 0x40), count * 24, len(h))
    logical = max((o[3] + o[4] - 1 for o in struct.iter_unpack("<6I", objects)), default=0)
    pmap = span(h, dword(h, 0x48), logical * 4, len(h))
    physical = dword(h, 0x80)
    if physical < pos:
        raise ValueError("LE data page offset precedes member")
    span(data, physical, (pages - 1) * page_size + (last_size or page_size), end)
    consumed = set()
    fp = span(h, dword(h, 0x68), 4 * (pages + 1), len(h))
    first = dword(h, 0x6C)
    fix = span(h, first, dword(fp, pages * 4), len(h))
    result = []
    for size, base, flags, page, n, _ in struct.iter_unpack("<6I", objects):
        if (
            not n
            or page < 1
            or page + n - 1 > logical
            or not (n - 1) * page_size < size <= 0xA0000
        ):
            raise ValueError("unsupported LE object span")
        logical_pages = range(page - 1, page - 1 + n)
        if not consumed.isdisjoint(logical_pages):
            raise ValueError("LE objects share a logical page")
        consumed.update(logical_pages)
        image = bytearray()
        sites = {}
        for j in range(n):
            i = page - 1 + j
            number = int.from_bytes(pmap[4 * i : 4 * i + 3], "big")
            kind = pmap[4 * i + 3]
            if kind == 3:
                number, length, stored = 0, page_size, bytes(page_size)
            elif kind or not 1 <= number <= pages:
                raise ValueError("unsupported LE page encoding")
            else:
                length = (last_size or page_size) if number == pages else page_size
                stored = span(data, physical + (number - 1) * page_size, length, end)
            needed = min(size - len(image), page_size)
            image.extend(stored[:needed])
            image.extend(bytes(needed - min(needed, length)))
            if not number:
                continue
            i -= sum(pmap[4 * k + 3] == 3 for k in range(i))
            a, b = struct.unpack_from("<II", fp, i * 4)
            for rec in page_fixups(span(fix, a, b - a, len(fix)), j * page_size, count):
                if rec.offset < 0 or rec.offset + 4 > size:
                    raise ValueError("LE fixup outside object")
                if sites.setdefault(rec.offset, rec) != rec:
                    raise ValueError("conflicting LE page-boundary fixups")
        image.extend(bytes(size - len(image)))
        offsets = sorted(sites)
        if any(b - a < 4 for a, b in itertools.pairwise(offsets)):
            raise ValueError("overlapping LE fixups")
        result.append(Object(base, flags, bytes(image), tuple(sites.values())))
    return LEImage(tuple(result))


def modules(data):
    pos = dword(data, 60) if data[:2] == b"MZ" else 0
    if data[pos : pos + 2] != b"W3":
        return {"": load(data, pos, len(data))}
    n = word(data, pos + 4)
    tab = span(data, pos + 16, 16 * n, len(data))
    entries = list(struct.iter_unpack("<8sII", tab))
    result = {}
    for i, (name, offset, header_bytes) in enumerate(entries):
        end = entries[i + 1][1] if i + 1 < n else len(data)
        key = name.decode("ascii").rstrip(" \0")
        if (
            not key
            or key in result
            or offset < pos + 16 + 16 * n
            or not offset < offset + header_bytes <= end
        ):
            raise ValueError("invalid W3 member directory")
        result[key] = load(data, offset, end, offset + header_bytes)
    return result


def mov32_cases(img, ordinal, cross=()):
    if not 1 <= ordinal <= len(img.objects):
        raise ValueError("invalid LE object ordinal")
    obj = img.objects[ordinal - 1]
    if not obj.code32:
        raise ValueError("expected executable 32-bit object")
    fixups = {f.offset: f for f in obj.fixups}
    protected = {i for f in obj.fixups for i in range(f.offset, f.offset + 4)}
    for off in range(len(obj.data) - 4):
        op = obj.data[off]
        if not 0xB8 <= op <= 0xBF:
            continue
        value = f"{int.from_bytes(obj.data[off + 1 : off + 5], 'little')}u"
        if protected.intersection(range(off, off + 5)):
            fix = fixups.get(off + 1)
            if not fix or fix.relative or off in protected:
                continue
            if fix.target == ordinal:
                value = f"(base + {fix.addend}u)"
            elif off in cross:
                value = f"(target_base + {fix.addend}u)"
            else:
                continue
        yield off, op, value


def carry_sites(obj):
    protected = {i for f in obj.fixups for i in range(f.offset, f.offset + 4)}
    return [
        (off, op)
        for off, op in enumerate(obj.data)
        if op in (0xF5, 0xF8, 0xF9) and off not in protected
    ]


def zero_branches(obj):
    protected = {i for f in obj.fixups for i in range(f.offset, f.offset + 4)}
    for off, op in enumerate(obj.data[:-1]):
        if op in (0x74, 0x75) and off not in protected and off + 1 not in protected:
            yield off, op, obj.data[off + 1]


def register_loads(obj):
    protected = {i for f in obj.fixups for i in range(f.offset, f.offset + 4)}
    for off, op in enumerate(obj.data[:-1]):
        if op != 0x8B:
            continue
        m = obj.data[off + 1]
        mode, rm = m >> 6, m & 7
        if mode == 2 or (mode < 3 and rm == 4) or (mode == 0 and rm == 5):
            continue
        width = 3 if mode == 1 else 2
        if off + width <= len(obj.data) and protected.isdisjoint(range(off, off + width)):
            yield off, m, obj.data[off + 2] if mode == 1 else 0


def mov32_source(img, ordinal, *, require_moves=False, cross=(), carry=False, branches=False, loads=False):
    cases = list(mov32_cases(img, ordinal, cross))
    flags = carry_sites(img.objects[ordinal - 1]) if carry else []
    jumps = list(zero_branches(img.objects[ordinal - 1])) if branches else []
    transfers = list(register_loads(img.objects[ordinal - 1])) if loads else []
    if require_moves and not cases and not flags and not jumps and not transfers:
        raise ValueError("no supported instruction sites")
    lines = [
        "#include <stdint.h>",
        "int le_mov32(uint32_t *registers, uint32_t *ip, uint32_t base,",
        "             uint32_t offset, uint8_t opcode, uint32_t immediate"
        + (", uint32_t target_base, uint32_t bound" if cross else "")
        + ") {",
        "    if (*ip != base + offset) return 0;",
        "    switch (offset) {",
    ]
    for off, op, value in cases:
        lines.extend(
            [
                f"    case {off}:",
                f"        if ({'!bound || ' if off in cross else ''}opcode != {op} || immediate != {value}) return 0;",
                f"        registers[{op - 0xB8}] = {value};",
                "        *ip += 5;",
                "        return 1;",
            ]
        )
    for off, op in flags:
        result = {0xF5: "(3 - immediate)", 0xF8: "2", 0xF9: "3"}[op]
        lines.extend(
            [
                f"    case {off}:",
                f"        if (opcode != {op} || immediate > 1) return 0;",
                "        *ip += 1;",
                f"        return {result};",
            ]
        )
    for off, op, disp in jumps:
        relative = disp - 256 if disp >= 128 else disp
        lines.extend(
            [
                f"    case {off}:",
                f"        if (opcode != {op} || (immediate & ~256u) != {disp}) return 0;",
                f"        if ((immediate >> 8) == {int(op == 0x74)}) {{",
                f"            *ip += {2 + relative}; return 5;",
                "        }",
                "        *ip += 2; return 4;",
            ]
        )
    for off, m, disp in transfers:
        width = 3 if m >> 6 == 1 else 2
        lines.extend([f"    case {off}: {{", f"        if (opcode != 139 || immediate != {m | (disp << 8)}) return 0;"])
        if m >= 192:
            value = f"registers[{m & 7}]"
        else:
            lines.extend([
                "        const uint8_t *p = (const uint8_t *)(uintptr_t)registers[9];",
                "        if (!p) return 0;",
            ])
            value = "(uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24"
        lines.extend([f"        registers[{(m >> 3) & 7}] = {value};", f"        *ip += {width}; return 1;", "    }"])
    lines.extend(["    default: return 0;", "    }", "}", ""])
    return "\n".join(lines)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("input", type=Path)
    parser.add_argument("--member", default="")
    parser.add_argument("--object", type=int)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--format", choices=("image", "mov32-c"), default="image")
    parser.add_argument("--bases", type=lambda n: int(n, 0), nargs="+")
    args = parser.parse_args()
    try:
        images = modules(args.input.read_bytes())
        if args.object is None and args.output is None:
            for name, img in images.items():
                for i, obj in enumerate(img.objects, 1):
                    print(
                        name or args.input.name,
                        i,
                        len(obj.data),
                        hex(obj.base),
                        hex(obj.flags),
                        len(obj.fixups),
                    )
        elif (
            args.member in images
            and args.output
            and args.object
            and 1 <= args.object <= len(images[args.member].objects)
        ):
            img = images[args.member]
            if not img.objects[args.object - 1].code32:
                parser.error("expected executable 32-bit object")
            if args.format == "mov32-c":
                if args.bases:
                    parser.error("mov32-c binds the base at execution")
                args.output.write_text(mov32_source(img, args.object))
            else:
                args.output.write_bytes(
                    img.relocated(
                        args.object, args.bases or [o.base for o in img.objects]
                    )
                )
        else:
            parser.error("select an existing member and object with an output path")
    except ValueError as exc:
        parser.error(str(exc))
