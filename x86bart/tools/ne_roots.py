import re
import struct
import subprocess
from collections import defaultdict

from win16 import code_segment


def entry_table(data):
    ne = struct.unpack_from("<I", data, 60)[0]
    if data[:2] != b"MZ" or data[ne : ne + 2] != b"NE":
        raise ValueError("expected a Win16 NE file")
    off, size = struct.unpack_from("<HH", data, ne + 4)
    table = memoryview(data)[ne + off : ne + off + size]
    if len(table) != size:
        raise ValueError("truncated NE entry table")
    exports = {}
    at = ordinal = 0
    while at < size and table[at]:
        count, segment = struct.unpack_from("BB", table, at)
        at += 2
        for _ in range(count):
            ordinal += 1
            if segment == 0:
                continue
            if segment == 255:
                exports[ordinal] = struct.unpack_from("<BH", table, at + 3)
                at += 6
            else:
                exports[ordinal] = segment, struct.unpack_from("<H", table, at + 1)[0]
                at += 3
    ip, cs = struct.unpack_from("<HH", data, ne + 20)
    return ne, (cs, ip), exports


def instructions(image, start, end):
    rows = subprocess.check_output(
        ["ndisasm", "-w", "-b16", "-o", str(start), "-"], input=image[start : end + 15]
    )
    for line in rows.decode().splitlines():
        p, raw, op, *rest = line.split(maxsplit=3)
        ip = int(p, 16)
        if ip >= end:
            break
        yield ip, (bytes.fromhex(raw), op, rest[0] if rest else "")


class Disassembly(dict):
    def __init__(self, image):
        self.image = image
        super().__init__(instructions(image, 0, len(image)))

    def __missing__(self, ip):
        self.update(instructions(self.image, ip, min(ip + 128, len(self.image))))
        return self[ip]


bounded_switch = re.compile(
    rb"\x3d(..)(?:\x77.|\x76\x03\xe9..)\xd1\xe0\x93\x2e\xff\xa7(..)", re.DOTALL
)


def near_successors(ip, raw, op, arg, image, fixups):
    if raw[0] == 0x3D and (switch := bounded_switch.match(image, ip)):
        count = int.from_bytes(switch[1], "little") + 1
        table = int.from_bytes(switch[2], "little")
        end = table + 2 * count
        if (
            table == switch.end()
            and end <= len(image)
            and fixups.isdisjoint(range(ip, end))
        ):
            for (target,) in struct.iter_unpack("<H", image[table:end]):
                if target < len(image) and not table <= target < end:
                    yield target
    if (op == "call" or op.startswith(("j", "loop"))) and re.fullmatch(
        r"0x[0-9a-f]+", arg
    ):
        yield int(arg, 16)
    if op not in (
        "jmp",
        "ret",
        "retf",
        "iret",
        "iretd",
        "hlt",
        "db",
        "ud0",
        "ud1",
        "ud2",
    ):
        yield ip + len(raw)


def discover(data):
    ne, initial, exports = entry_table(data)
    segments = struct.unpack_from("<H", data, ne + 28)[0]
    pending = list(exports.values())
    if initial[0]:
        pending.append(initial)
    roots = defaultdict(set)
    for segment, ip in pending:
        roots[segment].add(ip)
    images = {}
    seen = defaultdict(set)
    while pending:
        segment, ip = pending.pop()
        if not 1 <= segment <= segments or ip in seen[segment]:
            continue
        if segment not in images:
            targets = {}
            try:
                image, fix = code_segment(data, segment, internal_targets=targets)
            except ValueError:
                images[segment] = None
                continue
            operands = {
                pos: (kind, exports.get(off) if seg == 255 else (seg, off))
                for pos, (kind, (seg, off)) in targets.items()
            }
            images[segment] = (
                image,
                fix,
                operands,
                Disassembly(image),
            )
        if images[segment] is None:
            continue
        image, fix, operands, rows = images[segment]
        if not 0 <= ip < len(image) or ip in fix:
            continue
        raw, op, arg = rows[ip]
        if op in ("db", "ud0", "ud1", "ud2"):
            continue
        seen[segment].add(ip)
        if len(raw) == 5 and raw[0] in (0x9A, 0xEA):
            kind, target = operands.get(ip + 1, (None, None))
            if kind != 3:
                kind, target = operands.get(ip + 3, (None, None))
                if kind == 2 and target and fix.isdisjoint((ip + 1, ip + 2)):
                    target = target[0], int.from_bytes(raw[1:3], "little")
                else:
                    target = None
            if target and 1 <= target[0] <= segments:
                roots[target[0]].add(target[1])
                pending.append(target)
        pending.extend(
            (segment, target)
            for target in near_successors(ip, raw, op, arg, image, fix)
        )
    return {seg: offsets & seen[seg] for seg, offsets in roots.items()}
