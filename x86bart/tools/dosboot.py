import re
import struct
import zlib

import dosblocks


def emit(args, work, runtime, base):
    sector = args.dos_boot.read_bytes()
    source = args.input.read_bytes()
    if (
        len(sector) != 512
        or sector[-2:] != b"\x55\xaa"
        or sector[54:62] not in (b"FAT12   ", b"FAT16   ")
    ):
        raise ValueError("expected a FAT12 or FAT16 volume boot sector")
    if sector[11:13] != b"\x00\x02" or b"IO      SYSMSDOS   SYS" not in sector:
        raise ValueError("unsupported DOS bootstrap")
    pattern = rb"\xbb(..)\xb9(..)\x50\x52\x51\xe8..\x72.\xb0\x01\xe8..\x59\x5a\x58\x72.\x05\x01\x00\x83\xd2\x00\x03\x1e\x0b\x7c\xe2\xe2\x8a\x2e\x15\x7c\x8a\x16\x24\x7c\x8b\x1e..\xa1..\xea(..)(..)"
    matches = list(re.finditer(pattern, sector, re.DOTALL))
    if len(matches) != 1:
        raise ValueError("unsupported DOS bootstrap sector loop or handoff")
    m = matches[0]
    dest, sectors, ip, cs = (int.from_bytes(g, "little") for g in m.groups())
    size = sectors * 512
    if not (
        dest == cs * 16
        and 0x500 <= dest
        and dest + size <= 0x7C00
        and ip < size <= len(source)
    ):
        raise ValueError("unsupported DOS bootstrap extent")
    copy = list(
        re.finditer(
            rb"\x0e\x1f\xb9(..)\xf3\xa4\x06\xb8(..)\x50\xcb", source[:size], re.DOTALL
        )
    )
    additional = []
    copies = 0
    descriptor = b""
    if len(copy) == 1:
        copies, destination = (int.from_bytes(g, "little") for g in copy[0].groups())
        if destination < copies <= size:
            additional = [(base, destination)]
            descriptor = struct.pack("<3H", copies, destination, copy[0].end() - 1)
    record = (
        struct.pack("<4H", cs, ip, 0x7C00 + m.end() - 5, 0x7C00 + m.start())
        + m[0]
        + descriptor
    ).ljust(70, b"\0")
    code = source[:size]
    if args.boot_body:
        if not descriptor:
            raise ValueError("unsupported DOS bootstrap copy")
        jumps = [
            m.start()
            for m in re.finditer(
                re.escape(struct.pack("<BHH", 0xEA, ip, cs)), source[:copies]
            )
        ]
        if len(jumps) != 1 or not 0 < len(source) - copies <= 0xA0000 - dest:
            raise ValueError("unsupported file-image handoff")
        record = struct.pack("<6H", cs, ip, 0, 0, jumps[0], copies).ljust(70, b"\0")
        code = source[copies:]
        pre = dosblocks.generate(
            args, work / "vector-roots", code, base * 16, [(base, ip)], 0, []
        )
        lowered = {int(pos, 16) for pos in re.findall(r"FIP\(0x([a-f0-9]+),", pre)}
        additional = []
        for pair in re.finditer(rb"\xc7\x06(..)(..)\x8c\x0e(..)", code, re.DOTALL):
            off, target, seg = (int.from_bytes(g, "little") for g in pair.groups())
            if not (
                off < 1024 and off % 4 == 0 and seg == off + 2 and target < len(code)
            ):
                continue
            if pair.start() in lowered and pair.start() + 6 in lowered:
                additional.append((base, target))
    n = dosblocks.emit(
        args, work, runtime, (code, base * 16, (base, ip), []), additional, fixed=True
    )
    with (work / "aot_cfg.h").open("a") as out:
        out.write("#define AOT_MODE 5\n")
    (work / "boot-handoff.bin").write_bytes(record + struct.pack("<I28x", zlib.crc32(source)))
    return n
