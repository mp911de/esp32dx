import argparse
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
import frinc
import win16
from rvmodule import publish

BART = Path(__file__).resolve().parents[1]
BASE = 0x2000


def array(declaration, values):
    return declaration + "[]={\n" + ",\n".join(map(str, values)) + "\n};\n"


def emit(work, image, lo, entries, signature):
    slots = max(4, 1 << (2 * len(entries) - 1).bit_length())
    shift = 32 - (slots.bit_length() - 1)
    table = ["{0}"] * slots
    ranges = [f"{{{lo + signature},{lo + signature + 32}}}"]
    segs = [entries[0][0] >> 16]
    body = [
        '#include "aot_gen.h"',
        "u32 move(AotState *s, u32 entry) {",
        "    if (s->steps <= 0 || (s->eflags & 0x10100) || s->base[1] != s->sel[1] * 16u)",
        "        return AOT_INTERP;",
        "    const u8 *p=s->mem+s->base[1]+s->eip;",
        "    switch (entry) {",
    ]
    for index, (key, (offset, size)) in enumerate(entries):
        pos = ((key * 0x9E3779B1) & 0xFFFFFFFF) >> shift
        while table[pos] != "{0}":
            pos = (pos + 1) % slots
        table[pos] = f"{{0x{key:x},{index + 1},{index}}}"
        ranges.append(f"{{{lo + offset},{lo + offset + size}}}")
        segs.append(key >> 16)
        op = image[offset]
        test = " || ".join(f"p[{i}] != {image[offset + i]}" for i in range(size))
        body.append(f"    case {index}: {{")
        body.append(
            f"        if (s->eip != {key & 65535} || {test}) return AOT_INTERP;"
        )
        if op == 0xFA:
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
        "#define AOT_MODE 1\n"
    )
    (work / "aot_tab.c").write_text(
        '#include "aot_gen.h"\nextern AotFn move;\n'
        + array("const AotEntry aot_hash", table)
        + array("AotFn *const aot_fn", ["move"] * len(segs))
        + array("const AotRange aot_range", ranges)
        + array("const u16 aot_segs", segs)
        + array("const u32 aot_reloc", [0x7FFFFFFF])
        + array(
            "const u8 aot_image",
            [",".join(map(str, image[i : i + 32])) for i in range(0, len(image), 32)],
        )
    )


def translate(args, work):
    if getattr(args, "mz_member", None) is not None:
        container = args.input.read_bytes()
        offset = args.mz_member
        member = next((m for m in frinc.members(container) if m["offset"] == offset), None)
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
            loaded = frinc.load(
                args.input, work,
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
                data, _, _, fixups = frinc.load(
                    args.input, work, dos_primary=args.dos_primary
                )
            sites = dosdriver.emit(work, data, BASE, fixups)
        else:
            sites = win16.emit(work, data, args.ne_segment, BASE)
        shutil.copyfile(BART / "runtime/aot_gen.h", work / "aot_gen.h")
        (work / "aot_rt.c").touch()
    else:
        image, lo, entries, signature = dos622.resident(args.input.read_bytes(), BASE)
        emit(work, image, lo, entries, signature)
        sites = len(entries)
    publish(
        work,
        args.flags,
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
        description="Build an SD module from a DOS executable, MS-DOS 6.22 kernel or Win16 NE segment."
    )
    parser.add_argument("input", type=Path)
    parser.add_argument(
        "output",
        type=Path,
        help="SD module path b*.bin, or a new directory for --dos-banks",
    )
    parser.add_argument(
        "--qgen", type=Path, help="qgen executable for DOS COM/MZ"
    )
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--dos-banks", action="store_true", help="publish DOS full blocks as module files in a new output directory")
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
        and not args.qgen
    ):
        parser.error("DOS COM/MZ requires --qgen")
    for name in ("input", "output", "qgen", "flags", "dos_boot"):
        if getattr(args, name):
            setattr(args, name, getattr(args, name).resolve())
    if (
        (not args.dos_banks and not re.fullmatch(r"[bB][a-zA-Z0-9_.-]{0,48}\.bin", args.output.name))
        or args.input == args.output
    ):
        parser.error(
            "output must be a distinct b*.bin file with a name shorter than 54 bytes"
        )
    if not 0 < args.generation <= 0xFFFFFFFF:
        parser.error("expected a positive 32-bit generation")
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
    except ValueError as refusal:
        print(refusal, file=sys.stderr)
        sys.exit(3)
    except (OSError, struct.error, subprocess.SubprocessError) as error:
        sys.exit(str(error))
