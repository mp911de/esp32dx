import argparse
import itertools
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

import dos622
import dosbanks
import dosblocks
import dosboot
import dosdriver
import doskernel
import exepack
import mz_members
import pklite
import slr
import win16
from rvmodule import publish

BART = Path(__file__).resolve().parents[1]
BASE = 0x2000


def load_image(path, work, data=None, *, short_final_page=False, dos_primary=False):
    if data is None:
        data = path.read_bytes()
    if dos_primary and (len(data) < 64 or data[:2] != b"MZ"):
        raise ValueError("expected an MZ DOS primary with an NE, LE or W3 header")
    if data[:2] != b"MZ":
        if path.suffix.lower() != ".com" or not 0 < len(data) <= 0xFF00:
            raise ValueError("expected a DOS MZ or a 1..65280 byte flat COM file")
        return bytearray(data), BASE * 16 + 0x100, (BASE, 0x100), []
    if len(data) < 28:
        raise ValueError("truncated MZ header")
    last, pages, nr, paragraphs = struct.unpack_from("<4H", data, 2)
    header = paragraphs * 16
    end = (pages - 1) * 512 + (last or 512)
    ip, cs, table, overlay = struct.unpack_from("<4H", data, 20)
    if short_final_page and (pages - 1) * 512 < len(data) < end:
        print(
            f"MZ final page short by {end - len(data)} bytes, translating through EOF",
            file=sys.stderr,
        )
        end = len(data)
    if not pages or last > 511 or not 28 <= header < end <= len(data):
        raise ValueError("invalid MZ image extent")
    if nr and (table < 28 or table + 4 * nr > header):
        raise ValueError("invalid MZ relocation table")
    if overlay:
        raise ValueError("secondary MZ overlay has no standalone load address")
    if dos_primary:
        extra = struct.unpack_from("<I", data, 60)[0]
        if (
            table < 64
            or not 64 <= header <= extra
            or data[extra : extra + 2] not in (b"NE", b"LE", b"W3")
        ):
            raise ValueError("expected an MZ DOS primary with an NE, LE or W3 header")
        end = min(end, extra)
    elif header >= 64:
        extra = struct.unpack_from("<I", data, 60)[0]
        if extra and data[extra : extra + 2] in (b"NE", b"PE", b"LE", b"LX", b"W3"):
            raise ValueError("extended executable headers are unsupported")
    if end < len(data):
        print(
            f"MZ root ends at {end}, {len(data) - end} trailing bytes excluded",
            file=sys.stderr,
        )
    if data[28:32] == b"LZ91":
        packed = path
        if end < len(data):
            packed = work / "root.mz"
            packed.write_bytes(data[:end])
        unpacked, reloc = work / "unpacked.bin", work / "unpacked.rel"
        frinc = os.environ.get("FRINC")
        if not frinc:
            raise ValueError("LZEXE input: set FRINC to the frinc program")
        subprocess.run([frinc, "unlz", packed, unpacked, reloc], check=True)
        records = [line.split() for line in reloc.read_text().splitlines()]
        cs, ip = [int(x, 16) for x in records[0][1:]]
        fixups = [int(s, 16) * 16 + int(o, 16) for s, o in records[2:]]
        image = bytearray(unpacked.read_bytes())
    elif data[30:36] == b"PKLITE":
        image, cs, ip, fixups = pklite.unpack(data[:end], header)
    else:
        image = bytearray(data[header:end])
        fixups = [
            seg * 16 + off
            for off, seg in struct.iter_unpack("<HH", data[table : table + 4 * nr])
        ]
    if not fixups:
        expanded = exepack.unpack(image, cs, ip) or slr.unpack(image, cs, ip)
        if expanded is not None:
            image, cs, ip, fixups = expanded
    entry_cs = (BASE + cs) & 0xFFFF
    entry_offset = (entry_cs - BASE) * 16 + ip
    if not 0 <= entry_offset < len(image) or BASE * 16 + len(image) > 0xA0000:
        raise ValueError("entry or image outside supported conventional memory")
    last_end = 0
    for pos in sorted(fixups):
        if not last_end <= pos <= len(image) - 2:
            raise ValueError("out-of-range or overlapping DOS relocations")
        last_end = pos + 2
        old = struct.unpack_from("<H", image, pos)[0]
        struct.pack_into("<H", image, pos, (old + BASE) & 0xFFFF)
    return image, BASE * 16, (entry_cs, ip), sorted(fixups)


def discovered_keys(source, instructions):
    cs = None
    for line in source.read_text().splitlines():
        if label := re.match(r"^L([0-9a-f]{8}): \{", line):
            key = int(label[1], 16)
            cs = key >> 16
            yield key
        elif instructions and cs is not None and (ip := re.match(r"\s+FIP\(0x([0-9a-f]+),", line)):
            yield (cs << 16) | int(ip[1], 16)


def discover(args, work, image, lo, entry, protected):
    memory = bytearray(0x110000)
    memory[lo : lo + len(image)] = image
    mem, seeds = work / "mem.bin", work / "seeds.txt"
    mem.write_bytes(memory)
    seeds.write_text(
        f"range {lo:x} {lo + len(image):x}\nproc {entry[0]:x} {entry[1]:x}\n"
        + "".join(
            f"bad {(lo + i) // 16:x} {(lo + i) % 16:x}\n" for i in sorted(protected)
        )
    )
    env = dict(os.environ, AOT_MEM=str(mem), AOT_LIST=str(seeds), AOT_OUT=str(work))
    subprocess.run(
        [
            args.qgen,
            "-accel",
            "tcg",
            "-M",
            "isapc",
            "-cpu",
            "486",
            "-L",
            args.bios,
            "-display",
            "none",
            "-S",
            "-nodefaults",
        ],
        cwd=work,
        env=env,
        check=True,
        timeout=120,
    )
    if (work / "aot_image.bin").read_bytes() != image:
        raise ValueError("qgen returned a different guest image")
    entries = {}
    for source in work.glob("aot_gen*.c"):
        for key in discovered_keys(source, args.dos_primary):
            ip = key & 65535
            offset = (key >> 16) * 16 + ip - lo
            if not 0 <= offset < len(image) or not 0xB0 <= image[offset] <= 0xBF:
                continue
            size = 2 if image[offset] < 0xB8 else 3
            if ip + size >= 65536 or offset + size > len(image):
                continue
            if protected.isdisjoint(range(offset, offset + size)):
                entries[key] = (offset, size)
    if not entries:
        raise ValueError("no reachable plain MOV r8/r16, immediate sites")
    if len(entries) > 65536:
        raise ValueError("guest exceeds the 16-bit native dispatch label limit")
    return sorted(entries.items())


def array(declaration, values):
    return declaration + "[]={\n" + ",\n".join(map(str, values)) + "\n};\n"


def emit(
    work, image, lo, fixups, protected, entries, signature=None, activation_cs=None,
    primary=False
):
    hma = signature is not None
    if not hma:
        positions = (i for _, (i, _) in entries)
        if primary:
            positions = itertools.chain(positions, range(len(image) - 31))
        signature = next(
            (
                i
                for i in positions
                if i + 32 <= len(image)
                if len(set(image[i : i + 32])) > 12
                and protected.isdisjoint(range(i, i + 32))
            ),
            None,
        )
    if signature is None:
        raise ValueError("no relocation-free 32-byte module signature")
    slots = max(4, 1 << (2 * len(entries) - 1).bit_length())
    shift = 32 - (slots.bit_length() - 1)
    table = ["{0}"] * slots
    ranges = [f"{{{lo + signature},{lo + signature + 32}}}"]
    segs = [entries[0][0] >> 16 if activation_cs is None else activation_cs]
    body = [
        '#include "aot_gen.h"',
        "u32 move(AotState *s, u32 entry) {",
        "    if (s->steps <= 0 || (s->eflags & 0x10100) || s->base[1] != s->sel[1] * 16u)",
        "        return AOT_INTERP;",
        "    switch (entry) {",
    ]
    if hma:
        body.insert(-1, "    const u8 *p=s->mem+s->base[1]+s->eip;")
    for index, (key, (offset, size)) in enumerate(entries):
        pos = ((key * 0x9E3779B1) & 0xFFFFFFFF) >> shift
        while table[pos] != "{0}":
            pos = (pos + 1) % slots
        fn = 0 if activation_cs is not None else index + 1
        table[pos] = f"{{0x{key:x},{fn},{index}}}"
        if activation_cs is None:
            ranges.append(f"{{{lo + offset},{lo + offset + size}}}")
            segs.append(key >> 16)
        op = image[offset]
        test = " || ".join(f"p[{i}] != {image[offset + i]}" for i in range(size))
        body.append(f"    case {index}: {{")
        if hma:
            body.append(
                f"        if (s->eip != {key & 65535} || {test}) return AOT_INTERP;"
            )
        else:
            body.extend(
                [
                    f"        if (s->eip != {key & 65535} || s->base[1] > AOT_RAM - {size} - {key & 65535})",
                    "            return AOT_INTERP;",
                    "        const u8 *p = s->mem + s->base[1] + s->eip;",
                    f"        if ({test}) return AOT_INTERP;",
                ]
            )
        if hma and op == 0xFA:
            body.extend(
                [
                    "        if (s->base[1] + s->eip < 0x100000u || (s->vm && (s->eflags & 0x3000u) != 0x3000u)) return AOT_INTERP;",
                    "        s->eflags &= ~0x200u;",
                ]
            )
        else:
            reg = op - 0xB8 if size == 3 else op % 4
            bit = 8 if 0xB4 <= op < 0xB8 else 0
            mask = (0xFFFF if size == 3 else 0xFF) << bit
            imm = int.from_bytes(image[offset + 1 : offset + size], "little") << bit
            body.append(
                f"        s->r[{reg}] = (s->r[{reg}] & 0x{~mask & 0xFFFFFFFF:x}u) | 0x{imm:x}u;"
            )
        body.extend(
            [
                f"        s->eip += {size};",
                "        s->steps--;",
                "        return AOT_LEAVE;",
                "    }",
            ]
        )
    body += ["    default: return AOT_INTERP;", "    }", "}"]
    (work / "aot_cold0.c").write_text("\n".join(body) + "\n")
    (work / "aot_rt.c").write_text("")
    shutil.copyfile(BART / "runtime/aot_gen.h", work / "aot_gen.h")
    (work / "aot_cfg.h").write_text(
        f"#define AOT_LO {lo}\n#define AOT_HI {lo + len(image)}\n#define AOT_FUNCS {len(segs)}\n"
        f"#define AOT_HASH_N {slots}\n#define AOT_HASH_SHIFT {shift}\n#define AOT_SIGNATURE 0\n"
        + ("#define AOT_MODE 1\n" if hma else "")
    )
    (work / "aot_tab.c").write_text(
        '#include "aot_gen.h"\nextern AotFn move;\n'
        + array("const AotEntry aot_hash", table)
        + array("AotFn *const aot_fn", ["move"] * len(segs))
        + array("const AotRange aot_range", ranges)
        + array("const u16 aot_segs", segs)
        + array("const u32 aot_reloc", [*fixups, 0x7FFFFFFF])
        + array(
            "const u8 aot_image",
            [",".join(map(str, image[i : i + 32])) for i in range(0, len(image), 32)],
        )
    )


def translate(args, work):
    if getattr(args, "mz_member", None) is not None:
        container = args.input.read_bytes()
        offset = args.mz_member
        member = mz_members.candidate(container, offset)
        if member is None:
            raise ValueError(f"no file-backed embedded MZ image at offset {offset}")
        args = argparse.Namespace(**vars(args))
        args.input = work / "member.exe"
        args.input.write_bytes(container[offset : offset + member["bytes"]])
    if args.dos_boot:
        sites = dosboot.emit(args, work, BART / "runtime", BASE)
    elif args.msdos622_blocks:
        sites = doskernel.emit(args, work, BART / "runtime", BASE)
    elif args.full_blocks or args.dos_banks:
        data = args.input.read_bytes()
        if (
            not args.dos_primary
            and data[:4] == b"\xff" * 4
            and args.input.suffix.lower() in (".sys", ".dos")
        ):
            strategy, interrupt = dosdriver.entry_points(data)
            loaded = data, BASE * 16, (BASE, strategy), []
            additional = [(BASE, interrupt)]
        else:
            loaded = load_image(
                args.input, work, data,
                short_final_page=args.dos_short_read, dos_primary=args.dos_primary,
            )
            image = loaded[0]
            additional = []
            if data[:2] == b"MZ" and image[:4] == b"\xff" * 4:
                try:
                    roots = dosdriver.entry_points(image)
                except ValueError:
                    roots = ()
                additional = [(BASE, ip) for ip in roots]
        if args.dos_banks:
            dosbanks.publish(args, work, BART / "runtime", loaded, additional, data)
            return
        sites = dosblocks.emit(args, work, BART / "runtime", loaded, additional)
    elif args.ne_segment is not None or args.dos_driver:
        data = args.input.read_bytes()
        if args.dos_driver:
            fixups = []
            if args.dos_primary or data[:2] == b"MZ":
                data, _, _, fixups = load_image(
                    args.input, work, data, dos_primary=args.dos_primary
                )
            sites = dosdriver.emit(work, data, BASE, fixups)
        else:
            sites = win16.emit(work, data, args.ne_segment, BASE)
        shutil.copyfile(BART / "runtime/aot_gen.h", work / "aot_gen.h")
        (work / "aot_rt.c").touch()
    elif args.msdos622:
        image, lo, entries, signature = dos622.resident(args.input.read_bytes(), BASE)
        emit(work, image, lo, [], set(), entries, signature)
        sites = len(entries)
    else:
        image, lo, entry, fixups = load_image(
            args.input, work,
            short_final_page=args.dos_short_read, dos_primary=args.dos_primary,
        )
        protected = set(fixups) | {i + 1 for i in fixups}
        entries = discover(args, work, image, lo, entry, protected)
        compact = len(entries) > 1023 or len({key >> 16 for key, _ in entries}) > 51
        emit(
            work,
            image,
            lo,
            fixups,
            protected,
            entries,
            activation_cs=entry[0] if compact else None,
            primary=args.dos_primary,
        )
        sites = len(entries)
    publish(
        work,
        args.flags,
        args.key_dir,
        args.generation,
        args.output,
        optimize=args.ne_segment is not None
        or args.full_blocks
        or args.dos_boot is not None
        or args.msdos622_blocks,
    )
    unit = (
        "basic blocks"
        if args.full_blocks or args.dos_boot
        else "instruction sites"
    )
    print(f"{args.output}: {sites} {unit}, {args.output.stat().st_size} bytes")


def main():
    parser = argparse.ArgumentParser(
        description="Build a signed SD module from a DOS executable, MS-DOS 6.22 kernel or Win16 NE segment."
    )
    parser.add_argument("input", type=Path)
    parser.add_argument(
        "output",
        type=Path,
        help="SD module path b*.bin, or a new directory for --dos-banks",
    )
    parser.add_argument(
        "--qgen", type=Path, help="patched qgen executable for DOS COM/MZ"
    )
    parser.add_argument(
        "--bios", type=Path, help="qgen PC BIOS directory for DOS COM/MZ"
    )
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--dos-banks", action="store_true", help="publish DOS full blocks as signed files in a new output directory")
    mode.add_argument(
        "--full-blocks",
        action="store_true",
        help="translate reachable DOS COM, MZ or device driver blocks",
    )
    mode.add_argument(
        "--dos-boot",
        type=Path,
        metavar="VBR",
        help="translate the bootstrap loaded by a DOS FAT volume boot sector",
    )
    mode.add_argument(
        "--dos-driver", action="store_true", help="raw or MZ DOS device driver"
    )
    parser.add_argument(
        "--dos-primary",
        action="store_true",
        help="translate the file-backed DOS region preceding an NE, LE or W3 header",
    )
    parser.add_argument(
        "--mz-member",
        type=lambda value: int(value, 0),
        metavar="OFFSET",
        help="translate the DOS image at a validated embedded MZ file offset",
    )
    parser.add_argument(
        "--dos-short-read",
        action="store_true",
        help="translate the file-backed prefix of an MZ with a short final page",
    )
    mode.add_argument(
        "--msdos622-blocks",
        action="store_true",
        help="translate the resident MS-DOS 6.22 kernel with qgen",
    )
    mode.add_argument(
        "--msdos622", action="store_true", help="MS-DOS 6.22 resident kernel image"
    )
    mode.add_argument(
        "--ne-segment", type=int, help="Win16 NE code segment ordinal, starting at 1"
    )
    parser.add_argument(
        "--flags", required=True, type=Path, help="firmware toolchain/cflags"
    )
    parser.add_argument(
        "--key-dir", required=True, type=Path, help="existing sign.py key directory"
    )
    parser.add_argument("--generation", type=int, default=1)
    parser.add_argument(
        "--work",
        type=Path,
        help="keep intermediate C, ELF and input files in a new directory",
    )
    parser.add_argument(
        "--boot-body",
        action="store_true",
        help="translate the file image loaded by the DOS bootstrap",
    )
    args = parser.parse_args()
    if args.mz_member is not None and (
        args.ne_segment is not None
        or args.dos_boot
        or args.msdos622
        or args.msdos622_blocks
    ):
        parser.error("--mz-member selects the embedded DOS image")
    if args.dos_primary and (
        args.dos_boot or args.msdos622 or args.msdos622_blocks or args.ne_segment is not None
    ):
        parser.error("--dos-primary applies to MZ DOS code")
    if args.boot_body and not args.dos_boot:
        parser.error("--boot-body requires --dos-boot VBR")
    if args.dos_short_read and (
        args.dos_driver
        or args.dos_boot is not None
        or args.msdos622
        or args.msdos622_blocks
        or args.ne_segment is not None
    ):
        parser.error("--dos-short-read applies to DOS executables")
    if (
        args.ne_segment is None
        and not args.msdos622
        and not args.dos_driver
        and (not args.qgen or not args.bios)
    ):
        parser.error("DOS COM/MZ requires --qgen and --bios")
    for name in ("input", "output", "qgen", "bios", "flags", "key_dir", "dos_boot"):
        if getattr(args, name):
            setattr(args, name, getattr(args, name).resolve())
    if (
        (not args.dos_banks and not re.fullmatch(r"[bB][a-zA-Z0-9_.-]{0,48}\.bin", args.output.name))
        or args.input == args.output
    ):
        parser.error(
            "output must be a distinct b*.bin file with a name shorter than 54 bytes"
        )
    if (
        not 0 < args.generation <= 0xFFFFFFFF
        or not (args.key_dir / "lab.pem").is_file()
    ):
        parser.error(
            "expected a positive 32-bit generation and an existing signing key"
        )
    if args.work:
        work = args.work.resolve()
        work.mkdir()
        translate(args, work)
    else:
        with tempfile.TemporaryDirectory() as tmp:
            translate(args, Path(tmp))


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, struct.error, subprocess.SubprocessError) as error:
        sys.exit(str(error))
