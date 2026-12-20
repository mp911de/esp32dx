import os
import re
import struct
import tempfile
import zlib
from pathlib import Path

import dosblocks
import rvmodule


def publish(args, work, runtime, loaded, additional, original):
    if args.output.exists():
        raise ValueError("bank output must be a new directory")
    image, lo, entry, _ = loaded
    code, entries, bounds, signature = dosblocks.lower(
        args, work, loaded, additional, 65536
    )
    functions = {
        int(fn): body
        for fn, body in re.findall(
            r"^u32 aot_f(\d+)\(AotState \*s, u32 entry\)\n(\{.*?^\}\n)(?=\s*(?:u32 aot_f|\Z))",
            code.replace('#include "aot_gen.h"', ""),
            re.MULTILINE | re.DOTALL,
        )
    }
    if set(functions) != set(range(len(bounds))):
        raise ValueError("incomplete DOS function bodies")
    groups = [[]]
    size = 0
    for fn in range(len(bounds)):
        if groups[-1] and (
            size + len(functions[fn]) > 2100000 or len(groups[-1]) >= 1023
        ):
            groups.append([])
            size = 0
        groups[-1].append(fn)
        size += len(functions[fn])
    start = bounds[signature][0]
    source_crc = zlib.crc32(original)
    source_id = struct.pack("<I28x", source_crc)
    release = zlib.crc32(b"BART-DOS-BANK-1\0" + source_id)
    payloads = []
    previous = -1
    for number, group in enumerate(groups):
        unit = work / f"unit-{number:04x}"
        unit.mkdir()
        local = {fn: i for i, fn in enumerate(group, 1)}
        rows = [(key, local[fn], label) for key, fn, label in entries if fn in local]
        low, high = min(row[0] for row in rows), max(row[0] for row in rows)
        if low <= previous:
            raise ValueError("overlapping DOS bank dispatch keys")
        previous = high

        def edge(m, targets=local):
            ip, fn, label = m.groups()
            target = targets.get(int(fn))
            return f"CHAIN({ip}, {target}, {label});" if target else f"JUMP_OUT({ip});"

        bodies = ["u32 aot_f0(AotState *s, u32 entry) { return AOT_INTERP; }\n"]
        for fn in group:
            body = re.sub(r"CHAIN\((0x[0-9a-f]+), (\d+), (\d+)\);", edge, functions[fn])
            bodies.append(f"u32 aot_f{local[fn]}(AotState *s, u32 entry)\n" + body)
        count = len(bodies)
        config = (
            f"#define AOT_LO {lo}\n#define AOT_HI {lo + len(image)}\n"
            f"#define AOT_FUNCS {count}\n#define AOT_ENTRIES {len(rows)}\n"
            + "".join(f"u32 aot_f{i}(AotState *, u32);\n" for i in range(count))
        )
        ranges = [(start, start + 16), *(bounds[fn] for fn in group)]
        dosblocks.write_unit(
            unit, runtime, loaded, "".join(bodies), rows, ranges, 0, config, entry[0]
        )
        payload = rvmodule.link(unit, args.flags, args.generation, optimize=True)
        blob = bytearray(payload.read_bytes())
        struct.pack_into("<H", blob, 132, 1)
        blob[150:256] = bytes(106)
        struct.pack_into("<H", blob, 150, entry[0])
        struct.pack_into("<II4H", blob, 184, low, high, number, len(groups), *entry)
        blob[200:232] = source_id
        struct.pack_into("<H", blob, 254, 7)
        release = zlib.crc32(blob, release)
        payload.write_bytes(blob)
        payloads.append(payload)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as temp:
        staged = Path(temp) / "banks"
        staged.mkdir()
        for number, payload in enumerate(payloads):
            with payload.open("r+b") as f:
                f.seek(152)
                f.write(struct.pack("<I28x", release))
            dest = staged / f"b{release:08x}{source_crc:08x}-{number:04x}.bin"
            rvmodule.store(payload, dest)
        os.rename(staged, args.output)
    print(
        f"{args.output}: {len(entries)} DOS block entries, {len(payloads)} banks"
    )
