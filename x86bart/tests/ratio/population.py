import re
import struct
import subprocess
from enum import Enum

DATA = {"MEM": (0x25A98, 0x25C20), "TOPBENCH": (0x27DD5, 0x282AE)}
GAMES = ("WOLF3D", "TOPBENCH")
PROGRAMS = (*GAMES, "CHKDSK", "FC", "MEM")


def guest(folder):
    fresh = folder / "fresh"
    if folder.name in GAMES:
        wolf = folder.name == "WOLF3D"
        seeds = fresh / ("g/seeds.txt" if wolf else "seeds.txt")
        _, first, last = seeds.read_text().splitlines()[0].split()
        lo, hi = int(first, 16), int(last, 16)
        with (fresh / ("g/mem1.bin" if wolf else "run/loop/mem.bin")).open("rb") as stream:
            stream.seek(lo)
            image = stream.read(hi - lo)
        if not image or len(image) != hi - lo:
            raise ValueError(f"{folder.name}: incomplete memory range")
        return lo, image
    cle = (fresh / "input.cle").read_bytes()
    origin, length, count, entries = struct.unpack_from("<4I", cle)
    if not length or len(cle) != 24 + length + 4 * (count + entries):
        raise ValueError(f"{folder.name}: incomplete CLE")
    image = bytearray(cle[16:16 + length])
    for offset in struct.unpack_from(f"<{count}I", cle, 16 + length):
        word, = struct.unpack_from("<H", image, offset)
        struct.pack_into("<H", image, offset, (word + 0x2000) & 65535)
    return 0x20000 + origin, bytes(image)


def copies(module, image):
    if len(module) < 256 or module[:4] != b"BART":
        raise ValueError("invalid module header")
    found = []
    offset = module.find(image)
    if offset >= 0:
        found.append(f"{len(image)} image bytes at {offset}")
    if module[134:150] in image:
        anchor, = struct.unpack_from("<I", module, 128)
        if anchor or any(module[134:150]):
            found.append("16 image bytes at 134")
    return found


MARKERS = re.compile(
    r"^L([a-f0-9]{4})([a-f0-9]{4}):|^\s*FIP\((0x[0-9a-f]+)|^\s*(NATIVE_|REP_)|o_ = LD8\(cs_base \+ (0x[0-9a-f]+)",
    re.MULTILINE,
)


def measure_coverage(folder, built, executed):
    base, image = guest(folder)
    sites = {}
    for line in (folder / "decoded").read_text().splitlines():
        pc, length, _ = line.split("\t", 2)
        pc, length = int(pc, 16), int(length)
        if not 1 <= length <= 15 or not base <= pc < pc + length <= base + len(image):
            raise ValueError(f"invalid instruction at {pc:x}")
        sites[pc] = length
    emitted = set()
    for path in (built / "src").glob("aot_*[0-9].c"):
        for match in MARKERS.finditer(path.read_text()):
            if match[1]:
                cs, ip = int(match[1], 16) * 16, int(match[2], 16)
            else:
                emitted.add(cs + (ip if match[4] else int(match[3] or match[5], 16)))
    if emitted != sites.keys():
        raise ValueError(f"{folder.name}: changed coverage at {min(emitted ^ sites.keys()):x}, review workload")
    used = {byte for pc, length in sites.items() for byte in range(pc, pc + length)}
    data = used.intersection(range(*DATA.get(folder.name, (0, 0))))
    observed = {byte for pc in executed for byte in range(pc, pc + sites[pc])}
    if not observed or observed & data:
        raise ValueError(f"{folder.name}: empty execution or execution inside declared data")
    sections = subprocess.check_output(["riscv32-esp-elf-size", "-A", built / "mod/module.elf"], text=True)
    text = int(re.search(r"^\.text\s+(\d+)", sections, re.MULTILINE)[1])
    return text, len(used - data), len(data), len(observed)


def shortest(ops):
    labels = {op[1]: i for i, op in enumerate(ops) if op[0] == "label"}
    left = [0] * (len(ops) + 1)
    for i in range(len(ops) - 1, -1, -1):
        kind = ops[i][0]
        after = 0 if kind in ("jump", "leave") else left[i + 1]
        if kind in ("br", "brcond"):
            target = labels[ops[i][-1]]
            if target < i:
                raise ValueError("backward branch inside an instruction")
            after = left[target] if kind == "br" else min(after, left[target])
        left[i] = (kind != "label") + after
    return left[0]


Open = Enum("Open", "NOTHING INSTRUCTION INTERPRETED")


def operations(folder, ir, ran):
    lo, hi = DATA.get(folder.name, (0, 0))
    code, data = set(), set()
    for line in (folder / "decoded").read_text().splitlines():
        pc, length, _ = line.split("\t", 2)
        pc = int(pc, 16)
        (data if pc < hi and pc + int(length) > lo else code).add(pc)
    run, module, state = {}, 0, Open.NOTHING
    ops = []
    for line in [*ir.read_text().splitlines(), "end"]:
        op = line.split()
        if op[:1] in (["end"], ["insn"]) and state is not Open.NOTHING:
            if pc in code:
                run[pc] = min(run.get(pc, len(ops)), shortest(ops))
                module += sum(o[0] != "label" for o in ops)
            elif pc not in data and state is not Open.INTERPRETED:
                raise ValueError(f"{folder.name}: IR instruction at {pc:x} outside the decoded map")
        if op[:1] == ["block"]:
            key = int(op[1], 16)
            base, pc = (key >> 16) * 16, (key >> 16) * 16 + (key & 65535)
            state = {"code": Open.NOTHING, "interp": Open.INTERPRETED}.get(op[2], Open.INSTRUCTION)
            ops = []
        elif op[:1] == ["insn"]:
            pc, ops = base + int(op[1], 16), []
            if state is Open.NOTHING:
                state = Open.INSTRUCTION
        elif op[:1] == ["end"]:
            state = Open.NOTHING
        elif line.startswith("  "):
            if state is Open.NOTHING:
                raise ValueError(f"{folder.name}: IR operation outside an instruction")
            ops.append(op)
    if not module:
        raise ValueError(f"{folder.name}: no operations in {ir}")
    return (
        sum(count * run.get(pc, 0) for pc, count in ran.items()),
        sum(count for pc, count in ran.items() if pc not in run),
        module,
        len(code),
    )


def instructions(elf):
    listing = subprocess.check_output(["riscv32-esp-elf-objdump", "-dz", "-j", ".text", elf], text=True)
    found = re.findall(r"^\s*[0-9a-f]+:\t([0-9a-f]{4}|[0-9a-f]{8}) +\t(\S+)", listing, re.MULTILINE)
    if not found or any(name.startswith(".") for _, name in found):
        raise ValueError(f"{elf}: no code or undecoded words in .text")
    return len(found), sum(len(word) // 2 for word, _ in found)
