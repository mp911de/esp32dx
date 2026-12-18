import argparse
import hashlib
import os
import re
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

import win16
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils
from ne_roots import entry_table

SLOT = 0x4A000000
HEADER = struct.Struct("<4s3I32s16s")
SEGMENT = struct.Struct("<HH3HHI48s")


def short_witnesses(image, mutable):
    for width in (8, 4, 2):
        positions = []
        for pos in range(len(image) - width + 1):
            if positions and pos < positions[-1] + width:
                continue
            if mutable.isdisjoint(range(pos, pos + width)) and len(
                set(image[pos : pos + width])
            ) >= min(4, width):
                positions.append(pos)
                if len(positions) == 3:
                    return width, positions
    raise ValueError("insufficient immutable bytes for owner-checked segment")


def produce(source, generation, key, work, *, legacy=False):
    ne = struct.unpack_from("<I", source, 60)[0]
    if source[:2] != b"MZ" or source[ne : ne + 2] != b"NE":
        raise ValueError("expected an NE application or library")
    count = struct.unpack_from("<H", source, ne + 28)[0]
    if not 0 < generation <= 0xFFFFFFFF or not count:
        raise ValueError("invalid generation or segment count")
    bodies = [
        (
            '#include "aot_gen.h"\n#include <stddef.h>\n'
            "_Static_assert(offsetof(AotState,eip)==32 && offsetof(AotState,steps)==112 && "
            'offsetof(AotState,mem)==136 && sizeof(AotState)<=168, "NE RV32 frame");'
        )
    ]
    table = ne + struct.unpack_from("<H", source, ne + 34)[0]
    name_at = ne + struct.unpack_from("<H", source, ne + 38)[0]
    if name_at >= len(source) or name_at + 1 + source[name_at] > len(source):
        raise ValueError("invalid resident module name")
    name = source[name_at + 1 : name_at + 1 + source[name_at]]
    owner = (
        struct.pack("<HB13s", count, len(name), name)
        if 0 < len(name) <= 13 and name.isascii()
        else bytes(16)
    )
    _, initial, exports = entry_table(source)
    entries = {}
    for segment, offset in (*exports.values(), initial):
        entries.setdefault(segment, set()).add(offset)
    owned = False
    rows = []
    total = 0
    for ordinal in range(1, count + 1):
        try:
            words = set()
            image, fixups = win16.code_segment(source, ordinal, word_operands=words)
            stored_mutable = fixups.copy()
            for match in re.finditer(rb"\x1e\x58\x90", image):
                stored_mutable.update((match.start(), match.start() + 1))
            loader_moves = win16.loader_mov_ax(image, entries.get(ordinal, ()), fixups)
            mutable = stored_mutable.copy()
            for ip in loader_moves:
                mutable.update(range(ip, ip + 3))
            body, sites = win16.native_step(
                image, fixups, words, f"segment_{ordinal}", loader_moves=loader_moves
            )
            width = 16
            try:
                anchors = win16.witnesses(image, mutable)
            except ValueError:
                if legacy or not any(owner):
                    anchors = win16.witnesses(image, stored_mutable)
                    if loader_moves:
                        body, sites = win16.native_step(
                            image, fixups, words, f"segment_{ordinal}"
                        )
                else:
                    width, anchors = short_witnesses(image, mutable)
        except (ValueError, struct.error) as error:
            print(f"segment {ordinal}: {error}")
            continue
        keys = bytearray(
            b"".join(image[p : p + width].ljust(16, b"\0") for p in anchors)
        )
        if width < 16:
            owned = True
            sector, _, _, allocation = struct.unpack_from(
                "<4H", source, table + 8 * (ordinal - 1)
            )
            struct.pack_into("<2H", keys, 12, sector, allocation)
        rows.append(
            (
                ordinal,
                len(image) - 1,
                *anchors,
                width if width != 16 else 0,
                bytes(keys),
            )
        )
        bodies.append(body)
        total += sites
    if owned and not any(row[-2] == 0 for row in rows):
        raise ValueError("no independent resident segment witness")
    if not rows:
        raise ValueError("no eligible segments")
    text = HEADER.size + SEGMENT.size * len(rows)
    shutil.copyfile(
        Path(__file__).resolve().parents[1] / "runtime/aot_gen.h", work / "aot_gen.h"
    )
    (work / "aot_cfg.h").write_text("")
    (work / "segments.c").write_text("\n".join(bodies))
    (work / "link.ld").write_text(
        f"SECTIONS {{ . = {SLOT + text}; .code : {{ *(.text*) *(.rodata*) }} }}"
    )
    subprocess.run(
        [
            "riscv32-esp-elf-gcc",
            "-march=rv32i",
            "-mabi=ilp32",
            "-O2",
            "-fno-jump-tables",
            "-fno-tree-switch-conversion",
            "-msmall-data-limit=0",
            "-nostdlib",
            "-Wl,--no-relax",
            "-T",
            "link.ld",
            "segments.c",
            "-o",
            "segments.elf",
        ],
        cwd=work,
        check=True,
    )
    subprocess.run(
        [
            "riscv32-esp-elf-objcopy",
            "-O",
            "binary",
            "--only-section=.code",
            "segments.elf",
            "code.bin",
        ],
        cwd=work,
        check=True,
    )
    native = (work / "code.bin").read_bytes()
    syms = subprocess.check_output(
        ["riscv32-esp-elf-nm", "segments.elf"], cwd=work, text=True
    )
    entries = {
        int(o): int(pc, 16)
        for pc, o in re.findall(r"^([a-f0-9]+) T segment_(\d+)$", syms, re.MULTILINE)
    }
    size = text + len(native)
    if size < 256 or size > 3 << 20:
        raise ValueError("module outside slot bounds")
    directory = bytearray()
    for ordinal, last, a, b, c, width, keys in rows:
        pc = entries[ordinal]
        if pc % 4 or not SLOT + text <= pc <= SLOT + size - 4:
            raise ValueError("invalid native entry")
        directory.extend(SEGMENT.pack(ordinal, last, a, b, c, width, pc, keys))
    payload = (
        HEADER.pack(
            b"BNE3" if owned else b"BNE2",
            generation,
            len(rows),
            size,
            hashlib.sha256(source).digest(),
            owner if owned else bytes(16),
        )
        + directory
        + native
    )
    envelope = struct.pack("<4sHHII", b"BART", 1, 7, len(payload), SLOT)
    r, s = utils.decode_dss_signature(
        key.sign(envelope + payload, ec.ECDSA(hashes.SHA256()))
    )
    print(
        f"{len(rows)}/{count} segments, {total} sites, {len(native)} native code bytes"
    )
    return envelope + r.to_bytes(32, "big") + s.to_bytes(32, "big") + payload


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--generation", type=int, required=True)
    parser.add_argument("--key", type=Path, required=True)
    parser.add_argument(
        "--bne2",
        action="store_true",
        help="emit bundles for loaders without Windows segment ownership checks",
    )
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        result = produce(
            args.input.read_bytes(),
            args.generation,
            serialization.load_pem_private_key(args.key.read_bytes(), None),
            Path(work),
            legacy=args.bne2,
        )
    with tempfile.NamedTemporaryFile(dir=args.output.parent, delete=False) as out:
        try:
            out.write(result)
            out.close()
            os.replace(out.name, args.output)
        finally:
            Path(out.name).unlink(missing_ok=True)
