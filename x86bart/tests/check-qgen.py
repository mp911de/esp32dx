import argparse
import collections
import enum
import hashlib
import os
import re
import resource
import runpy
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import threading
import zlib
from concurrent.futures import ProcessPoolExecutor
from multiprocessing import get_context
from pathlib import Path

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
gather = runpy.run_path(str(HERE / "check-cle.py"), run_name="gather")["gather"]
SEGMENT = 0x2000
local = threading.local()
LOAD_OPTION_SETS = ([], ["--short-final-page"], ["--dos-primary"], ["--short-final-page", "--dos-primary"])
STATUS_PREFIX = "= "
ServerState = enum.Enum("ServerState", "NOT_STARTED SERVING DEAD")
Reading = enum.Enum("Reading", "ACCEPTED REJECTED_BY_CLETS REJECTED_BY_FRINC REJECTED_BY_BOTH")


def run_allowing_exit_1(command, **options):
    done = subprocess.run([str(c) for c in command], capture_output=True, timeout=600, close_fds=False, **options)
    if done.returncode not in (0, 1):
        raise RuntimeError(f"{command}: exit {done.returncode}, {done.stderr[-300:]!r}")
    return done


class Server:
    def __init__(self, tool):
        self.tool = tool
        self.state = ServerState.NOT_STARTED

    def run(self, command):
        if self.state is ServerState.DEAD:
            raise RuntimeError(f"{self.tool} {command}: server is dead")
        if self.state is ServerState.NOT_STARTED:
            self.process = subprocess.Popen([self.tool, "each"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
            self.state = ServerState.SERVING
        limit = threading.Timer(600, self.process.kill)
        limit.start()
        try:
            self.process.stdin.write("\t".join(map(str, command)) + "\n")
            self.process.stdin.flush()
            lines = []
            for line in self.process.stdout:
                if line.startswith(STATUS_PREFIX):
                    status = int(line[len(STATUS_PREFIX):])
                    if status not in (0, 1):
                        raise RuntimeError(f"{self.tool} {command}: exit {status}")
                    return status, lines
                lines.append(line)
        except BrokenPipeError:
            self.state = ServerState.DEAD
            raise
        finally:
            limit.cancel()
        self.state = ServerState.DEAD
        raise RuntimeError(f"{self.tool} {command}: exit {self.process.wait()}")


def run_in_server(tool, *command):
    return local.__dict__.setdefault(tool, Server(tool)).run(command)


def load_with_frinc(args, data, suffix, work):
    path = work / f"program{suffix}"
    path.write_bytes(data)
    status, lines = run_in_server(args.frinc, "driver", path)
    if not status:
        roots = [int(x, 16) for x in lines[0].split()]
        return bytearray(data), 0, list(dict.fromkeys((0, r) for r in roots)), []
    for options in LOAD_OPTION_SETS:
        image, table = work / "image", work / "table"
        if run_in_server(args.frinc, "load", path, image, table, *options)[0]:
            continue
        lines = [line.split() for line in table.read_text().splitlines()]
        origin = int(lines[0][1], 16) - SEGMENT * 16
        loaded = bytearray(image.read_bytes())
        entries = [((int(lines[1][1], 16) - SEGMENT) & 65535, int(lines[1][2], 16))]
        fixups = [int(line[0], 16) for line in lines[2:]]
        if data[:2] == b"MZ":
            path = work / "inner"
            path.write_bytes(loaded)
            status, lines = run_in_server(args.frinc, "driver", "--mz", path)
            if not status:
                entries += [(0, int(x, 16)) for x in lines[0].split()]
        for at in fixups:
            word = struct.unpack_from("<H", loaded, at)[0]
            struct.pack_into("<H", loaded, at, (word - SEGMENT) & 65535)
        return loaded, origin, list(dict.fromkeys(entries)), fixups
    return None


def parse_cle(cle):
    origin, size, nfixup, nentry = struct.unpack_from("<4I", cle)
    at = 16 + size
    fixups = list(struct.unpack_from(f"<{nfixup}I", cle, at))
    entries = [(s, o) for o, s in struct.iter_unpack("<HH", cle[at + 4 * nfixup : -8])]
    good = zlib.crc32(cle[:-4]) == struct.unpack("<I", cle[-4:])[0] and nentry == len(entries)
    return good, bytearray(cle[16:at]), origin, entries, fixups


def ne_offset(data):
    at = struct.unpack_from("<I", data, 60)[0] if data[:2] == b"MZ" and len(data) >= 64 else len(data)
    return at if data[at : at + 2] == b"NE" else 0


def ne_segments(data, ne):
    count, table = (struct.unpack_from("<H", data, ne + at)[0] for at in (28, 34))
    return [struct.unpack_from("<3H", data, ne + table + 8 * index) for index in range(count)]


def segments_match(cle, data, ne):
    segments, shift = ne_segments(data, ne), struct.unpack_from("<H", data, ne + 50)[0]
    count = len(segments)
    if struct.unpack_from("<I", cle)[0] != 0x80000000 | count or zlib.crc32(cle[:-4]) != struct.unpack("<I", cle[-4:])[0]:
        return False
    at = 16 + 4 * count
    for (sector, length, flags), size in zip(segments, struct.unpack_from(f"<{count}I", cle, 16)):
        start = sector << shift
        expected = 0 if flags & 1 else length or 65536
        if size != expected or cle[at : at + size] != data[start : start + size]:
            return False
        at += size
    return True


def mz_program(code, fixup):
    header = struct.pack("<2s13H", b"MZ", (32 + len(code)) % 512, 1, 1, 2, 0, 0xFFFF, 0, 0x100, 0, 0, 0, 28, 0)
    return header + struct.pack("<HH", fixup, 0) + code


def check_relocation_exits(args, work):
    count, failures = collections.Counter(), []
    cases = (
        ("xor ax,ax / mov ax,SEG", "31c0b8050050f4", 3, 0),
        ("xor eax,eax / mov ax,SEG", "6631c0b8050050f4", 4, 1),
        ("xor eax,eax / mov eax,SEG", "6631c066b80500000050f4", 5, 1),
        ("mov ax,SEG that wraps", "b8003050f4", 1, 0),
    )
    for index, (name, code, at, exits) in enumerate(cases):
        folder = work / f"case{index}"
        folder.mkdir()
        data = mz_program(bytes.fromhex(code), at)
        (folder / "program.exe").write_bytes(data)
        cle, marked = folder / "program.cle", folder / "marked.ir"
        run_allowing_exit_1([args.clets, folder / "program.exe", "-o", cle])
        done = run_allowing_exit_1([args.qgen, cle, "-o", marked])
        count["fallback programs"] += 1
        if done.returncode:
            failures.append(f"{name}: qgen exit {done.returncode} {done.stderr.decode()[-200:]}")
            continue
        text = marked.read_text()
        if f"\nreloc_exits {exits}\n" not in text:
            failures.append(f"{name}: expected {exits} reloc_exits")
        if exits:
            count["fallback programs sent to the interpreter"] += 1
            if re.search(r"\$[0-9a-f]*005\b", text):
                failures.append(f"{name}: a segment value is in the IR without a mark")
    return count, failures


def check_plain_far_target(args, work):
    folder = work / "far"
    folder.mkdir()
    (folder / "program.exe").write_bytes(mz_program(bytes.fromhex("7405ea07000020f40000"), 8))
    cle, marked = folder / "program.cle", folder / "marked.ir"
    run_allowing_exit_1([args.clets, folder / "program.exe", "-o", cle])
    count, failures = collections.Counter({"plain far target programs": 1}), []
    done = run_allowing_exit_1([args.qgen, cle, "-o", marked])
    (folder / "code").mkdir()
    if done.returncode or run_allowing_exit_1([args.emit, marked, folder / "code"]).returncode:
        return count, ["plain far target: not translated"]
    code = "".join((folder / "code" / f"aot_gen{i}.c").read_text() for i in range(16))
    if "L20000007:" not in code:
        failures.append("plain far target: no block at the offset the case needs")
    if not re.search(r"cs_base = 0x20000u;\s+eip = 0x7u;\s+JUMP_OUT\(0x7\);", code):
        failures.append("plain far target: the C links to the block at the build address")
    return count, failures


def com_image(*parts):
    image = bytearray(0xFF00)
    for offset, code in parts:
        image[offset - 0x100 : offset - 0x100 + len(code)] = code
    return bytes(image)


def translated(args, folder, data, suffix):
    folder.mkdir()
    source, cle, marked = folder / f"program{suffix}", folder / "program.cle", folder / "marked.ir"
    source.write_bytes(data)
    run_allowing_exit_1([args.clets, source, "-o", cle], check=True)
    run_allowing_exit_1([args.qgen, cle, "-o", marked], check=True)
    return cle, marked


def cle_file(first, image, entries, fixups=(), sizes=()):
    width = 2 if first >> 30 == 3 else 1
    data = struct.pack("<4I", first, len(image), len(fixups) // width, len(entries) // 2)
    data += struct.pack(f"<{len(sizes)}I", *sizes) + image + struct.pack(f"<{len(fixups)}I", *fixups)
    data += struct.pack(f"<{len(entries)}{'I' if width == 2 else 'H'}", *entries) + bytes(4)
    return data + struct.pack("<I", zlib.crc32(data))


def com_cle(code):
    return cle_file(0x100, code, (0x100, 0))


def ne_cle(*segments, fixups=(), entries=(0, 1)):
    return cle_file(0x80000000 | len(segments), b"".join(segments), entries, fixups, [len(s) for s in segments])


def flat_cle(*segments, fixups=()):
    return cle_file(0xC0000000 | len(segments), b"".join(segments), (1, 0), fixups, [len(s) for s in segments])


def translate(args, path, data, *options):
    cle, marked = path.with_suffix(".cle"), path.with_suffix(".ir")
    cle.write_bytes(data)
    try:
        done = subprocess.run([args.qgen, *options, cle, "-o", marked], capture_output=True, timeout=20)
    except subprocess.TimeoutExpired:
        return "hangs", {}, ""
    if done.returncode:
        return f"exit {done.returncode} {done.stderr[-100:]!r}", {}, ""
    text = marked.read_text()
    blocks = re.findall(r"^block (\S+) (\S+) (\S+) (\d+) ", text, re.M)
    return None, {int(key, 16): (kind, int(following, 16), int(count)) for key, kind, following, count in blocks}, text


def check_long_code(args, work):
    count, failures = collections.Counter(), []
    interrupt, end = bytes.fromhex("cd20"), b"\xc3"
    cases = [(f"{n} POPA", com_cle(b"\x61" * n + interrupt), 0x20000100, n + 1) for n in (80, 200)]
    for n in (120, 400):
        code = b"".join(b"\xc7\x05" + struct.pack("<2I", 4 * i, 0x11220000 + i) for i in range(n)) + end
        fixups = [word for i in range(n) for word in (10 * i + 2, 4 << 16)]
        cases.append((f"{n} relocated MOV", flat_cle(code, bytes(4 * n), fixups=fixups), 0x00100000, n + 1))
    steps = b"".join(b"\xb8" + struct.pack("<H", 0x1234 + 7 * i) + b"\xa3" + struct.pack("<H", 0x4000 + 2 * i) for i in range(10))
    cases.append(("ENTER in a block with 511 temporaries", com_cle(bytes.fromhex("c8100000") + b"\x61" * 74 + steps + interrupt), 0x20000100, 96))
    for index, (name, data, at, instructions) in enumerate(cases):
        wrong, blocks, _ = translate(args, work / f"long{index}", data)
        count["long straight programs"] += 1
        got = 0
        while at in blocks and blocks[at][0] != "interp":
            _, following, n = blocks.pop(at)
            at, got = following, got + n
        if wrong or got != instructions or blocks:
            failures.append(f"{name}: {wrong or f'{got} of {instructions} instructions translated in one row'}")
    return count, failures


def check_shadows_at_the_end(args, work):
    count, failures = collections.Counter(), []
    (work / "compare.exe").write_bytes(mz_program(bytes.fromhex("fb3d0000"), 2))
    run_allowing_exit_1([args.clets, work / "compare.exe", "-o", work / "compare.cle"], check=True)
    cases = (
        ("STI before a relocated CMP", (work / "compare.cle").read_bytes(), 0x20000000),
        ("STI at the end of a COM file", com_cle(b"\xfb"), 0x20000100),
        ("STI at the end of a segment", ne_cle(b"\xfb"), 0x00010000),
        ("MOV SS at the end of a segment", ne_cle(bytes.fromhex("8ed0")), 0x00010000),
        ("INC and MOV SS at the end of a COM file", com_cle(bytes.fromhex("408ed0")), 0x20000101),
    )
    for index, (name, data, at) in enumerate(cases):
        wrong, blocks, _ = translate(args, work / f"shadow{index}", data)
        count["interrupt shadows without a next block"] += 1
        if wrong or blocks.get(at, ("missing",))[0] != "interp":
            failures.append(f"{name}: {wrong or 'the instruction is not left to the interpreter'}")
    return count, failures


def check_segment_end(args, work):
    count, failures = collections.Counter(), []
    for index, (name, at, code) in enumerate((("RET at FFFF", 0xFFFF, "c3"), ("STI at FFFF", 0xFFFF, "fb"), ("XOR up to FFFF", 0xFFFE, "31c0"))):
        segment = bytearray(b"\xe9" + struct.pack("<H", at - 3)).ljust(0x10000, b"\0")
        segment[at:] = bytes.fromhex(code)
        wrong, blocks, _ = translate(args, work / f"top{index}", ne_cle(bytes(segment)))
        count["instructions at the end of a 64 KiB segment"] += 1
        if wrong or blocks.keys() != {0x00010000} or any(following <= key for key, (_, following, _) in blocks.items()):
            failures.append(f"{name} of a segment: {wrong or f'blocks {blocks}'}")
    return count, failures


def check_ends_of_code(args, work):
    count, failures = collections.Counter(), []
    text = b"text that is no code"
    after = bytes.fromhex("40c3")
    cases = (
        ("VMMjmp", flat_cle(bytes.fromhex("cd2001800100") + text), {0x00100000}),
        ("VMMcall", flat_cle(bytes.fromhex("cd2001000100") + after), {0x00100000, 0x00100006}),
        ("relocated far jump", ne_cle(bytes.fromhex("ea07000100") + after, fixups=(3, 4)), {0x00010000}),
        ("relocated far call", ne_cle(bytes.fromhex("9a07000100") + after, fixups=(3, 4)), {0x00010000, 0x00010005}),
        ("32-bit jump out of the segment", com_cle(bytes.fromhex("66e900000100") + after), {0x20000100}),
        ("invalid instruction", com_cle(bytes.fromhex("0fff") + after), {0x20000100}),
        ("LAR of 32 bits in a real mode program", com_cle(bytes.fromhex("660f02db") + after), {0x20000100, 0x20000104}),
        ("INT 27h", com_cle(bytes.fromhex("ba0002cd27") + after), {0x20000100, 0x20000103}),
        ("INT 28h", com_cle(bytes.fromhex("ba0002cd28") + after), {0x20000100, 0x20000103, 0x20000105}),
    )
    for index, (name, data, expected) in enumerate(cases):
        wrong, blocks, _ = translate(args, work / f"end{index}", data)
        count["instructions that end or do not end a path"] += 1
        if wrong or blocks.keys() != expected:
            failures.append(f"{name}: {wrong or f'blocks at {[hex(key) for key in blocks]}'}")
    return count, failures


def check_stack_after_popf(args, work):
    count, failures = collections.Counter(), []
    for name, pop in (("POPF", 0x9D), ("POP AX", 0x58)):
        code = bytes([0xBC, 0x00, 0x02, pop]) + bytes.fromhex("89e2b88025cd21c3")
        wrong, blocks, _ = translate(args, work / name, com_cle(code + bytes(0x100 - len(code)) + bytes(4 * [0x90]) + b"\xcf"))
        count["handlers at an address taken from the stack pointer"] += 1
        if wrong or 0x20000202 not in blocks:
            failures.append(f"{name}: {wrong or f'no block at the handler, blocks at {[hex(key) for key in blocks]}'}")
    return count, failures


def check_bswap(args, work):
    count, failures = collections.Counter(), []
    narrow, wide = bytes.fromhex("0fc8c3"), bytes.fromhex("660fc8c3")
    cases = (("16-bit code", com_cle(wide), 0x20000100, True), ("16-bit code, no size prefix", com_cle(narrow), 0x20000100, False),
             ("flat code", flat_cle(narrow), 0x00100000, True), ("flat code, size prefix", flat_cle(wide), 0x00100000, False))
    for index, (name, data, at, translates) in enumerate(cases):
        wrong, blocks, text = translate(args, work / f"bswap{index}", data)
        count["BSWAP instructions"] += 1
        if wrong or (blocks[at][0] == "code", "\n  bswap32 " in text) != (translates, translates):
            failures.append(f"BSWAP in {name}: {wrong or blocks[at][0]}")
    return count, failures


def check_resident(args, work):
    count, failures = collections.Counter(), []
    for name, data, refused in (("a real mode program", com_cle(b"\xc3"), False), ("an NE program", ne_cle(b"\xc3"), True), ("a flat program", flat_cle(b"\xc3"), True)):
        wrong, _, _ = translate(args, work / name.replace(" ", "-"), data, "--resident")
        count["uses of --resident"] += 1
        if bool(wrong) != refused or (refused and "with segments" not in wrong):
            failures.append(f"--resident for {name}: {wrong or 'taken without a word'}")
    return count, failures


def exepack_program(ip, skipped, start, load):
    prefix, tail = b"\xe9\x1a\x00", b"\xb4\x4c\xcd\x21" + bytes(15)
    stream = prefix + b"X\x1a\x00\xb1" + tail + struct.pack("<H", len(tail)) + b"\xb2"
    packed = stream.ljust(32, b"\xff") + bytes(16 * (skipped - 1))
    stub = bytearray(load + 64)
    struct.pack_into("<7H", stub, 0, 0, 0, 0, load + 64 + 34, 0x100, 8, 3 + skipped - 1)
    if ip == 18:
        struct.pack_into("<H", stub, 14, skipped)
    stub[ip - 2 : ip + len(start)] = b"RB" + start
    stub[load : load + 5] = b"\xbe" + struct.pack("<H", load + 64) + b"\x0e\x1f"
    stub += struct.pack("<HH", 1, 7) + bytes(30)
    data = packed + bytes(stub)
    size = 32 + len(data)
    header = struct.pack("<2s15H", b"MZ", size % 512, (size + 511) // 512, 0, 2, 0, 0xFFFF, 8, 0x100, 0, ip, len(packed) // 16, 28, 0, 0, 0)
    return header + data, prefix + b"X" * 26 + tail


def check_exepack(args, work):
    count, failures = collections.Counter(), []
    cases = (
        ("header of 16 bytes", 16, 1, "8be88cc0", 0xA1),
        ("header of 18 bytes", 18, 1, "8cc0", 0x9E),
        ("header of 16 bytes and another start", 16, 1, "958cc0", 0x90),
        ("header of 18 bytes and another start", 18, 1, "958cc0", 0xB0),
        ("header of 18 bytes and paragraphs to skip", 18, 5, "8cc0", 0x9E),
    )
    for index, (name, ip, skipped, start, load) in enumerate(cases):
        data, image = exepack_program(ip, skipped, bytes.fromhex(start), load)
        cle, marked = translated(args, work / f"exepack{index}", data, ".exe")
        count["EXEPACK stubs"] += 1
        _, got, _, entries, fixups = parse_cle(cle.read_bytes())
        if got != image or entries != [(0, 0)] or fixups != [7]:
            failures.append(f"EXEPACK, {name}: {len(got)} bytes, entries {entries} and fixups {fixups}, not the program")
        elif "\nblock 2000001d " not in marked.read_text():
            failures.append(f"EXEPACK, {name}: the program is not translated")
    return count, failures


def pklite_com(code):
    table = bytes.fromhex("09010200000304050600000000000000000708090a0b0c0d")
    setup = bytes.fromhex("fd8bf84f4fbe000003f28bcad1e9f3a5")
    image = bytearray(160 - len(table))
    image[:6] = bytes.fromhex("b80000ba3412")
    image[0x2E:0x36] = b"\x0e\x01PKLITE"
    image[0x50 : 0x50 + len(setup)] = setup
    struct.pack_into("<H", image, 0x56, 0x100 + 160 - 2)
    return bytes(image) + table + b"\xc8\x06" + code + bytes.fromhex("03ff010000")


def check_pklite_com(args, work):
    count, failures = collections.Counter(), []
    code = bytes.fromhex("31c0c3")
    for index, suffix in enumerate((".com", ".exe")):
        source, marked = work / f"pklite{index}{suffix}", work / f"pklite{index}.ir"
        cle = work / f"pklite{index}.cle"
        source.write_bytes(pklite_com(code))
        count["COM files packed with PKLITE"] += 1
        if run_allowing_exit_1([args.clets, source, "-o", cle]).returncode or run_allowing_exit_1([args.qgen, cle, "-o", marked]).returncode:
            failures.append(f"PKLITE COM file named {suffix}: refused")
            continue
        _, got, origin, entries, _ = parse_cle(cle.read_bytes())
        if got != 2 * code or (origin, entries) != (0x100, [(0, 0x100)]) or "\nblock 20000100 " not in marked.read_text():
            failures.append(f"PKLITE COM file named {suffix}: {len(got)} bytes at {origin:x}, entries {entries}, not the program")
        loaded = load_with_frinc(args, source.read_bytes(), suffix, work)
        if not loaded or (bytes(loaded[0]), *loaded[1:]) != (2 * code, 0x100, [(0, 0x100)], []):
            failures.append(f"PKLITE COM file named {suffix}: frinc " + ("does not load the program" if loaded else "refuses it"))
    source = work / "compressed.exe"
    source.write_bytes(bytes.fromhex("535a444488f02733") + bytes(24))
    count["files of Microsoft COMPRESS refused"] += 1
    if not run_allowing_exit_1([args.clets, source, "-o", work / "compressed.cle"]).returncode:
        failures.append("a file of Microsoft COMPRESS is read as a COM file")
    if load_with_frinc(args, source.read_bytes(), ".exe", work):
        failures.append("frinc loads a file of Microsoft COMPRESS as a COM file")
    return count, failures


def check_converted_com(args, work):
    code = bytes.fromhex("31c0b80000cb")
    program = mz_program(code, 3)
    program = program[:2] + struct.pack("<HH", len(program), 1) + program[6:]
    loader = bytes.fromhex("e800005b508cc0051000ff6ff5")
    source, cle, marked = work / "converted.com", work / "converted.cle", work / "converted.ir"
    source.write_bytes(b"\xe9" + struct.pack("<H", 13 + len(program) + 8) + b"Converted\0\0\0\0" + program + bytes(8) + loader)
    run_allowing_exit_1([args.clets, source, "-o", cle], check=True)
    run_allowing_exit_1([args.qgen, cle, "-o", marked], check=True)
    count, failures = collections.Counter({"EXE programs converted to COM": 1}), []
    _, got, origin, entries, fixups = parse_cle(cle.read_bytes())
    if (got, origin, entries, fixups) != (code, 0, [(0, 0)], [3]) or "\nblock 20000000 " not in marked.read_text():
        failures.append(f"EXE converted to COM: {len(got)} bytes at {origin:x}, entries {entries} and fixups {fixups}, not the program")
    return count, failures


def check_overlay_number(args, work):
    code = bytes.fromhex("31c0b80000cb")
    program = bytearray(mz_program(code, 3))
    struct.pack_into("<H", program, 26, 0x6A09)
    source, cle = work / "overlay.exe", work / "overlay.cle"
    source.write_bytes(program)
    count, failures = collections.Counter({"EXE programs with an overlay number": 1}), []
    refused = run_allowing_exit_1([args.clets, source, "-o", cle]).returncode
    if refused or parse_cle(cle.read_bytes())[1:] != (code, 0, [(0, 0)], [3]):
        failures.append("EXE with an overlay number: " + ("refused" if refused else "not the program"))
    return count, failures


def check_floating_point_calls(args, work):
    count, failures = collections.Counter(), []
    for index, code in enumerate(("cd34c0", "cd35062001", "cd394604", "cd3b867001", "cd3cd907", "cd3cdd062001", "cd3d", "cd3e02")):
        call = bytes.fromhex(code)
        for name, data, at in (("COM", com_cle(call + b"\x40\xc3"), 0x20000100), ("NE", ne_cle(call + b"\x40\xc3"), 0x00010000)):
            wrong, blocks, _ = translate(args, work / f"float{index}{name}", data)
            count["calls of the floating point emulator"] += 1
            if wrong or blocks.keys() != {at, at + len(call)}:
                failures.append(f"{code} in {name}: {wrong or f'blocks at {[hex(key) for key in blocks]}'}")
    return count, failures


def check_code_tables(args, work):
    count, failures = collections.Counter(), []
    code = bytes.fromhex("2eff970601c3") + struct.pack("<3H", 0x10E, 0x112, 0x116) + bytes.fromhex("0d0a") + bytes.fromhex("ffc0c390") * 3
    wrong, blocks, _ = translate(args, work / "code-table", com_cle(code))
    count["tables in the code segment called with an unknown index"] += 1
    if wrong or any(0x20000000 + at not in blocks for at in (0x10E, 0x112, 0x116)):
        failures.append(f"table in the code segment: {wrong or sorted(map(hex, blocks))}")
    targets = (0x1F4, 0x1F6, 0x1F8, 0x1FA)
    for name, index, expected in (("masked", "83e303d1e3", targets), ("whole byte", "32ffd0e390", ())):
        code = bytes.fromhex("740ed0c58add" + index + "2effa71101f4") + struct.pack("<4H", *targets)
        wrong, blocks, _ = translate(args, work / f"index-{name[:5]}", com_cle(code.ljust(0xF4, b"\x90") + b"\x40\xc3" * 4))
        count["tables with an index of unknown origin"] += 1
        if wrong or [at for at in targets if 0x20000000 + at in blocks] != list(expected):
            failures.append(f"table with a {name} index: {wrong or sorted(map(hex, blocks))}")
    return count, failures


def check_handlers(args, work):
    handler = bytes.fromhex("cf")
    loops = {
        "a table": lambda at: b"\x0e\x1f\xbe" + struct.pack("<H", at + 23) + bytes.fromhex("b86025b903002e8b1483c602cd2140e2f5c3") + struct.pack("<3H", *(at + n for n in (30, 32, 34))),
        "constants that join": lambda at: b"\x0e\x1f\xba" + struct.pack("<H", at + 30) + b"\xbe" + struct.pack("<H", at + 32) + bytes.fromhex("7403ba") + struct.pack("<H", at + 34) + bytes.fromhex("b86025b90300cd2140e2fb8bd6cd21c390"),
    }
    count, failures = collections.Counter(), []
    for name, build in loops.items():
        for kind, program, at, base in (("COM", com_cle, 0x100, 0x20000000), ("NE", ne_cle, 0, 0x10000)):
            code = build(at).ljust(30, b"\x90") + (handler + b"\x90") * 3
            wrong, blocks, _ = translate(args, work / f"handlers-{len(name)}-{kind}", program(code))
            count["handlers set in a loop"] += 1
            missing = [n for n in (30, 32, 34) if base + at + n not in blocks]
            if wrong or missing:
                failures.append(f"{kind}, handlers from {name}: {wrong or f'no code at {missing} in {sorted(map(hex, blocks))}'}")
    code = bytes.fromhex("ba0e000e1fb86025cd21c39090cc") + b"\xcf"
    wrong, blocks, _ = translate(args, work / "handler", ne_cle(code))
    count["handlers of NE programs"] += 1
    if wrong or 0x1000E not in blocks:
        failures.append(f"NE, handler: {wrong or sorted(map(hex, blocks))}")
    return count, failures


def check_empty_areas(args, work):
    count, failures = collections.Counter(), []
    zeros, jump = 0x1000, b"\xc3".rjust(16, b"\x90")
    far = b"".join(b"\x9a" + struct.pack("<2H", 0x100 - 16 * n + 0x40, n) for n in range(4))
    for name, program, code, at in (
        ("COM", com_cle, b"\xe8" + struct.pack("<H", 0x3D) + jump, 0x20000100),
        ("NE", ne_cle, b"\xe8" + struct.pack("<H", 0x3D) + jump, 0x10000),
        ("flat", flat_cle, b"\xe8" + struct.pack("<I", 0x3B) + jump, 0x00100000),
        ("several segments", lambda data: cle_file(0x100, data, (0x100, 0), [0x100 + 5 * n + 3 for n in range(4)]), far + jump, 0x20000100),
    ):
        wrong, blocks, _ = translate(args, work / f"empty-{name[:4]}", program(code.ljust(0x40, b"\x90") + bytes(zeros) + b"\x40\xc3"))
        count["calls into an area of zeros"] += 1
        inside = [hex(k) for k in blocks if 0x40 <= ((k >> 16) - (at >> 16)) * (16 if program is not ne_cle else 0) + (k & 0xFFFF) - (at & 0xFFFF) < 0x40 + zeros - 16]
        if wrong or inside or at not in blocks:
            failures.append(f"{name}, call into zeros: {wrong or f'{len(inside)} blocks of zeros, first {inside[:3]}'}")
    wrong, blocks, _ = translate(args, work / "few-zeros", com_cle(bytes.fromhex("eb0190") + bytes(8) + b"\xc3"))
    count["short rows of zeros"] += 1
    if wrong or sum(n for _, _, n in blocks.values()) != 6:
        failures.append(f"8 zeros: {wrong or blocks}")
    return count, failures


def peak_bytes(args, path, data):
    cle = path.with_suffix(".cle")
    cle.write_bytes(data)
    process = subprocess.Popen([args.qgen, cle, "-o", path.with_suffix(".ir")])
    _, status, used = os.wait4(process.pid, 0)
    process.returncode = os.waitstatus_to_exitcode(status)
    return process.returncode, used.ru_maxrss * (1 if sys.platform == "darwin" else 1024)


def check_memory(args, work):
    count, failures = collections.Counter(), []
    blocks, limit = 20000, 4096
    for name, program in (("real mode", com_cle), ("flat", flat_cle)):
        small, least = peak_bytes(args, work / f"small-{name}", program(b"\xc3"))
        large, most = peak_bytes(args, work / f"large-{name}", program(b"\xf4" * blocks + b"\xc3"))
        count["programs of single instruction blocks held in little memory"] += 1
        if small or large or most - least > blocks * limit:
            failures.append(f"{name}: exit {small} and {large}, {(most - least) // blocks} bytes of memory for a block of one instruction, at most {limit}")
    starts, limit = 400, 128 << 10
    jumps = b"".join(b"\x0f\x84" + struct.pack("<H", 4 * (starts - i) + i - 4) for i in range(starts))
    _, least = peak_bytes(args, work / "one-start", com_cle(b"\x40" * starts + b"\xc3"))
    wrong, most = peak_bytes(args, work / "many-starts", com_cle(jumps + b"\x40" * starts + b"\xc3"))
    count["runs entered at every instruction held in little memory"] += 1
    if wrong or most - least > starts * limit:
        failures.append(f"run entered at every instruction: exit {wrong}, {(most - least) // starts} bytes of memory for a start, at most {limit}")
    return count, failures


def limit_file_size():
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (64, 64))


def check_edge_cases(args, work):
    count, failures = collections.Counter(), []
    for index, code in enumerate(("6766f3a5f4", "6667f3a5f4", "66f367a5f4")):
        _, marked = translated(args, work / f"prefix{index}", mz_program(bytes.fromhex(code) + bytes(8), 8), ".exe")
        count["prefix orders"] += 1
        text = marked.read_text()
        if re.findall(r"^  rep .*", text, re.M) != ["  rep 1a4 4 ds 1 0"]:
            failures.append(f"prefixes {code}: not one MOVSD with 32-bit addresses")
    wraps = (("NOP at FFFF", 0xFFFF, "90"), ("POPF at FFFF", 0xFFFF, "9d"), ("XOR across FFFF", 0xFFFE, "31c0"))
    for index, (name, at, code) in enumerate(wraps):
        data = com_image((0x100, b"\xe9" + struct.pack("<H", at - 0x103)), (at, bytes.fromhex(code)))
        _, marked = translated(args, work / f"wrap{index}", data, ".com")
        count["instructions at offset FFFF"] += 1
        for key, kind, following in re.findall(r"^block ([0-9a-f]{8}) (\S+) ([0-9a-f]{8})", marked.read_text(), re.M):
            if int(following, 16) & 0xFFFF <= int(key, 16) & 0xFFFF:
                failures.append(f"{name}: {kind} block {key} ends at {following}")

    for service in (0x81, 0x82):
        code = bytes.fromhex("80fc0177148adc32ffd1e3b4") + bytes([service]) + bytes.fromhex("cd2a2effa72001")
        data = com_image((0x100, code), (0x119, b"\xf4"), (0x120, bytes.fromhex("2401260190f490f4")))
        _, marked = translated(args, work / f"critical{service}", data, ".com")
        count["tables behind INT 2Ah"] += 1
        found = {key for key in ("20000124", "20000126") if f"block {key} " in marked.read_text()}
        if len(found) != (2 if service == 0x82 else 0):
            failures.append(f"INT 2Ah with AH {service:02x}h: {len(found)} of 2 table targets found")

    folder = work / "functions"
    folder.mkdir()
    for functions in (65535, 65536):
        blocks = "".join(f"block {n << 16:08x} interp {(n << 16) + 1:08x} 1 1 1\n  interp 0\nend\n" for n in range(functions))
        (folder / "many.ir").write_text(f"bart-ir 1\nrange 0 100000\nreloc_exits 0\n{blocks}blocks {functions}\n")
        out = folder / str(functions)
        out.mkdir()
        done = run_allowing_exit_1([args.emit, folder / "many.ir", out])
        count["function limit cases"] += 1
        if (done.returncode == 0) != (functions == 65535):
            failures.append(f"{functions} functions: qgen-emit exit {done.returncode}")

    cle, marked = translated(args, work / "publish", mz_program(bytes.fromhex("31c0" * 40 + "f4") + bytes(16), 90), ".exe")
    folder = work / "publish"
    out = folder / "junk.ir"
    for value in ("123junk", "0x10000", ""):
        done = subprocess.run([str(args.lisa), str(marked), "-o", str(out), "--tier", "0", "--base", value], capture_output=True, timeout=600)
        count["bad segments"] += 1
        if not done.returncode or out.exists():
            failures.append(f"lisa --base {value!r}: accepted")
        out.unlink(missing_ok=True)
    for name, source, command in (
        ("lisa", marked, lambda p: [args.lisa, p, "-o", p, "--tier", "0"]),
        ("qgen", cle, lambda p: [args.qgen, p, "-o", p]),
        ("clets", folder / "program.exe", lambda p: [args.clets, p, "-o", p]),
    ):
        same = folder / f"same-{name}{source.suffix}"
        original = source.read_bytes()
        same.write_bytes(original)
        done = run_allowing_exit_1(command(same), preexec_fn=limit_file_size)
        count["failed writes over the input"] += 1
        left = sorted(p.name for p in folder.glob(f"same-{name}*"))
        if not done.returncode or not same.exists() or same.read_bytes() != original or left != [same.name]:
            failures.append(f"{name}: a failed write over its input changed it or left files, exit {done.returncode}")
    return count, failures


def check(args, item):
    number, name, suffix, data = item
    count, failures, large = collections.Counter(), [], []
    cle = args.out / "cle" / f"{number}.cle"
    with tempfile.TemporaryDirectory(dir=args.out) as folder:
        work = Path(folder)
        source = work / f"program{suffix}"
        source.write_bytes(data)
        reading = Reading.REJECTED_BY_CLETS if run_in_server(args.clets, source, "-o", cle)[0] else Reading.ACCEPTED
        ne = ne_offset(data)
        if not ne:
            loaded = load_with_frinc(args, data, suffix, work)
            if loaded is None:
                reading = Reading.REJECTED_BY_BOTH if reading is Reading.REJECTED_BY_CLETS else Reading.REJECTED_BY_FRINC
        if ne and reading is Reading.REJECTED_BY_CLETS:
            if cle.exists():
                failures.append(f"{name}: clets left output after rejecting input")
            if any(not flags & 1 for _, _, flags in ne_segments(data, ne)):
                failures.append(f"{name}: clets rejects a Windows file with code")
            else:
                count["Windows files without code"] += 1
            return count, failures, large
        if reading is not Reading.ACCEPTED:
            if reading is not Reading.REJECTED_BY_FRINC and cle.exists():
                failures.append(f"{name}: clets left output after rejecting input")
            elif reading is not Reading.REJECTED_BY_BOTH:
                failures.append(f"{name}: clets and frinc disagree on acceptance")
                count["programs only one of clets and frinc reads"] += 1
            else:
                count["files rejected by both"] += 1
            return count, failures, large
        count["programs"] += 1
        if ne:
            if not segments_match(cle.read_bytes(), data, ne):
                failures.append(f"{name}: CLE file differs from the code segments of the program")
            count["CLE files compared with NE segments"] += 1
        else:
            good, image, origin, entries, fixups = parse_cle(cle.read_bytes())
            if not good or (image, origin, entries, fixups) != (loaded[0], loaded[1], loaded[2], sorted(loaded[3])):
                failures.append(f"{name}: CLE file differs from what frinc loads")
            count["CLE files compared with frinc"] += 1
        marked = work / "marked.ir"
        done = run_allowing_exit_1([args.qgen, cle, "-o", marked])
        text = marked.read_bytes() if not done.returncode else b""
        identity = work / "identity.ir"
        if text and run_in_server(args.lisa, marked, "-o", identity, "--tier", "0")[0]:
            again = run_allowing_exit_1([args.lisa, marked, "-o", identity, "--tier", "0"])
            return count, [f"{name}: lisa each failed, alone it gives exit {again.returncode}, {again.stderr[-200:]!r}"], large
        if not text or identity.read_bytes() != text:
            return count, [f"{name}: QGen or tier 0 identity failed, {done.stderr[-200:]!r}"], large
        count["tier 0 identities"] += 1
        instructions = re.findall(rb"^block \S+ \S+ \S+ (\d+) ", text, re.M)
        count["IR instructions"] += sum(map(int, instructions))
        count["blocks cut at a relocated value"] += int(re.search(rb"^reloc_exits (\d+)$", text, re.M)[1])
        blocks = len(instructions)
        if blocks > 1024:
            large.append((blocks, name))
    return count, failures, large


def container_and_members(args, item):
    name, _, data = item
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "container"
        path.write_bytes(data)
        status, lines = run_in_server(args.frinc, "members", path)
    if status:
        raise RuntimeError(f"{name}: frinc cannot read it")
    inner = [tuple(map(int, line.split()[:2])) for line in lines]
    return [item, *((f"{name}@{offset}", ".exe", data[offset : offset + size]) for offset, size in inner)]


def init_worker(args, containers):
    global shared
    shared = args, containers


def check_container(index):
    args, containers = shared
    found = []
    for part, (name, suffix, data) in enumerate(container_and_members(args, containers[index])):
        number = f"{index}-{part}"
        found.append((number, name, hashlib.sha256(data).digest(), *check(args, (number, name, suffix, data))))
    return found


def run_in_tempdir(args, special):
    with tempfile.TemporaryDirectory(dir=args.out) as folder:
        return special(args, Path(folder))


def main():
    parser = argparse.ArgumentParser(description="Check CLE files and the Translation IR of qgen")
    parser.add_argument("--clets", required=True, type=Path)
    parser.add_argument("--frinc", required=True, type=Path)
    parser.add_argument("--qgen", required=True, type=Path)
    parser.add_argument("--lisa", required=True, type=Path)
    parser.add_argument("--emit", required=True, type=Path, help="qgen-emit program")
    parser.add_argument("--accepted", type=Path, help="required program names relative to software/")
    parser.add_argument("--out", type=Path, default=ROOT / "firmware/build/check-qgen")
    parser.add_argument("inputs", nargs="+", type=Path)
    args = parser.parse_args()
    for key in ("clets", "frinc", "qgen", "lisa", "emit", "out"):
        if getattr(args, key):
            setattr(args, key, getattr(args, key).resolve())
    shutil.rmtree(args.out, ignore_errors=True)
    (args.out / "cle").mkdir(parents=True)

    containers = list(gather([p.resolve() for p in args.inputs]))
    order = sorted(range(len(containers)), key=lambda index: -len(containers[index][2]))
    with ProcessPoolExecutor(os.cpu_count(), get_context("fork"), init_worker, (args, containers)) as pool:
        extra = [pool.submit(run_in_tempdir, args, special) for special in (check_relocation_exits, check_plain_far_target, check_edge_cases, check_long_code, check_shadows_at_the_end, check_segment_end, check_ends_of_code, check_exepack, check_pklite_com, check_converted_com, check_overlay_number, check_code_tables, check_handlers, check_empty_areas, check_memory, check_stack_after_popf, check_bswap, check_floating_point_calls, check_resident)]
        done = dict(zip(order, pool.map(check_container, order)))
    count, failures, large, items = collections.Counter(), [], [], {}
    for index in range(len(containers)):
        for number, name, content, more, bad, big in done[index]:
            items[number] = name, content
            count += more
            failures += bad
            large += big
    for more, bad in (special.result() for special in extra):
        count += more
        failures += bad
    print(f"{len(items):8} inputs")
    print(f"{len({content for _, content in items.values()}):8} distinct inputs")
    readable = {p.stem for p in (args.out / "cle").glob("*.cle")}
    print(f"{len({items[n][1] for n in readable}):8} distinct programs")
    print(f"{len({p.read_bytes() for p in (args.out / 'cle').glob('*.cle')}):8} distinct CLE files")
    if args.accepted:
        names = {number: name.removeprefix(str(ROOT / "software") + "/") for number, (name, _) in items.items()}
        inventory = collections.Counter(name.split("/")[0] for name in names.values() if not name.endswith("/.DS_Store"))
        media = runpy.run_path(str(HERE / "check-corpus.py"))["table"]("Translation media")
        for directory, (minimum, _) in media.items():
            if inventory[directory] < int(minimum):
                failures.append(f"{directory}: only {inventory[directory]} of {minimum} required inputs")
        expected = set(args.accepted.read_text().splitlines())
        actual = {names[n] for n in readable}
        failures.extend(f"missing accepted program {name}" for name in sorted(expected - actual))
        failures.extend(f"unreviewed accepted program {name}" for name in sorted(actual - expected))
        if count["tier 0 identities"] != len(expected):
            failures.append(f"incomplete tier 0 identities: {count['tier 0 identities']} of {len(expected)}")
    for key, value in sorted(count.items()):
        print(f"{value:8} {key}")
    print(f"{len(large):8} programs above 1,024 blocks")
    for blocks, name in sorted(large, reverse=True):
        print(f"         {blocks} blocks {name.removeprefix(str(ROOT) + '/')}")

    for failure in failures[:20]:
        print("FAIL", failure[:300])
    print(f"{len(failures)} failures")
    return bool(failures) or not count["programs"]


if __name__ == "__main__":
    sys.exit(main())
