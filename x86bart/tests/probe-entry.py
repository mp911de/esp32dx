import argparse
import os
import re
import runpy
import struct
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser(
    description="Compare real-mode entry discovery at two DOS load bases"
)
parser.add_argument("qgen", type=Path)
parser.add_argument("bios", type=Path)
parser.add_argument("output", type=Path)
options = parser.parse_args()
qgen = options.qgen.resolve()
bios = options.bios.resolve()
out = options.output.resolve()
out.mkdir(parents=True)
fat = runpy.run_path(str(root / "firmware/native/net-fat.py"))["Fat"]
check_mz = runpy.run_path(str(root / "x86bart/tests/check-corpus.py"))["check_mz"]
cases = {
    "cat": ("firmware/build/native/alleycat/game.img", "CAT.EXE"),
    "monkey": ("firmware/build/native/monkey/game.img", "MONKEY/MONKEY.EXE"),
    "command": ("firmware/build/native/dos/msdos622.img", "COMMAND.COM"),
    "win": ("firmware/build/native/windows/wfw311.img", "WINDOWS/WIN.COM"),
    "wolf": ("software/.bart-corpus-v1/wolf-fd.img", "WOLF3D.EXE"),
}


def load(path, source, work):
    if source[:2] != b"MZ":
        if not path.endswith(".COM") or len(source) > 0xFF00:
            raise ValueError(f"{path}: unsupported format")
        return source, 0, 0x100, [], True
    check_mz(source)
    last, pages, nr, h = struct.unpack_from("<4H", source, 2)
    extent = (pages - 1) * 512 + (last or 512)
    if source[28:32] == b"LZ91":
        if len(source) != extent:
            raise ValueError("unhandled trailing data after packed executable")
        (work / "packed.exe").write_bytes(source)
        subprocess.run(
            [
                sys.executable,
                "-B",
                str(root / "x86bart/tools/unlz.py"),
                "packed.exe",
                "unpacked.bin",
                "unpacked.rel",
            ],
            cwd=work,
            check=True,
        )
        lines = [
            line.split() for line in (work / "unpacked.rel").read_text().splitlines()
        ]
        assert lines[0][0] == "entry" and lines[1][0] == "stack"
        cs, ip = [int(token, 16) for token in lines[0][1:]]
        fixups = [int(s, 16) * 16 + int(o, 16) for s, o in lines[2:]]
        return (work / "unpacked.bin").read_bytes(), cs, ip, fixups, False
    ip, cs, table = struct.unpack_from("<3H", source, 20)
    fixups = []
    for i in range(nr):
        off, seg = struct.unpack_from("<2H", source, table + 4 * i)
        fixups.append(seg * 16 + off)
    return source[16 * h : extent], cs, ip, fixups, False


for case, (image, path) in cases.items():
    work = out / case
    work.mkdir()
    raw = fat((root / image).read_bytes()).read(path)
    body, cs, ip, fixups, com = load(path, raw, work)
    print(
        case, len(body), f"entry {cs:04x}:{ip:04x}", len(fixups), "fixups", flush=True
    )
    bybase = []
    for base in (0x2000, 0x3900):
        target = work / f"{base:04x}"
        target.mkdir()
        lo = base * 16 + (0x100 if com else 0)
        hi = lo + len(body)
        assert lo <= (base + cs) * 16 + ip < hi <= 0xA0000
        data = bytearray(body)
        for offset in fixups:
            if not 0 <= offset <= len(data) - 2:
                raise ValueError("relocation outside body")
            old = struct.unpack_from("<H", data, offset)[0]
            struct.pack_into("<H", data, offset, (old + base) & 0xFFFF)
        memory = bytearray(0x110000)
        memory[lo:hi] = data
        mem = target / "mem.bin"
        mem.write_bytes(memory)
        seeds = target / "seeds.txt"
        seeds.write_text(f"range {lo:x} {hi:x}\nproc {base + cs:x} {ip:x}\n")
        env = dict(
            os.environ, AOT_MEM=str(mem), AOT_LIST=str(seeds), AOT_OUT=str(target)
        )
        with (target / "gen.log").open("w") as log:
            subprocess.run(
                [
                    str(qgen),
                    "-accel",
                    "tcg",
                    "-M",
                    "isapc",
                    "-cpu",
                    "486",
                    "-L",
                    str(bios),
                    "-display",
                    "none",
                    "-S",
                    "-nodefaults",
                ],
                env=env,
                stdout=log,
                stderr=subprocess.STDOUT,
                check=True,
                timeout=120,
            )
        assert (target / "aot_image.bin").read_bytes() == data
        stats = re.search(
            r"^functions (\d+) blocks (\d+) instructions (\d+) interpreted blocks (\d+) entries (\d+)$",
            (target / "gen.log").read_text(),
            re.MULTILINE,
        )
        assert stats
        disposition = {}
        for p in target.glob("aot_gen*.c"):
            for k, b in re.findall(
                r"^L([0-9a-f]{8}): \{\n(.*?)^\}$",
                p.read_text(),
                re.MULTILINE | re.DOTALL,
            ):
                key = int(k, 16)
                relative = ((key >> 16) - base, key & 65535)
                interpreted = bool(re.fullmatch(r"\s*INTERP\(0x[0-9a-f]+\);\s*", b))
                count = re.search(r"^\s*COUNT\((\d+)\);", b)
                disposition[relative] = (interpreted, int(count[1]) if count else None)
        assert (
            len(disposition) == int(stats[2])
            and sum(v[0] for v in disposition.values()) == int(stats[4])
            and (cs, ip) in disposition
        )
        print(
            f"{base:04x}",
            stats[0],
            "entry interpreted",
            disposition[(cs, ip)][0],
            flush=True,
        )
        entries = {
            int(k, 16)
            for k in re.findall(
                r"^E\(0x([0-9a-f]+),",
                (target / "aot_tab.inc").read_text(),
                re.MULTILINE,
            )
        }
        bybase.append(({((k >> 16) - base, k & 65535) for k in entries}, disposition))
    (ea, a), (eb, b) = bybase
    print("first differing entry label", sorted(ea ^ eb)[:1], "total", len(ea ^ eb))
    diffs = sorted(k for k in a.keys() | b.keys() if a.get(k) != b.get(k))
    print(
        "first differing block disposition or instruction count",
        diffs[:1],
        "total",
        len(diffs),
        flush=True,
    )
