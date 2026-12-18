import argparse
import csv
import runpy
import struct
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOLS = HERE.parent / "tools"
sys.path.insert(0, str(TOOLS))
from le import carry_sites, modules, mov32_cases, register_loads, zero_branches
from le_module import cross_bindings, payload


def compare(image, ordinal, signed, folder):
    cross = cross_bindings(image, ordinal)
    entries = list(mov32_cases(image, ordinal, cross))
    flags = carry_sites(image.objects[ordinal - 1])
    branches = list(zero_branches(image.objects[ordinal - 1]))
    loads = list(register_loads(image.objects[ordinal - 1]))
    sites = bytearray()
    for base in (0x70001000, 0x81002000):
        bases = [base + index * 0x100000 for index in range(len(image.objects))]
        original = image.relocated(ordinal, bases)
        for offset, opcode, _ in entries:
            if original[offset] != opcode:
                raise ValueError("relocation changes opcode")
            value = struct.unpack_from("<I", original, offset + 1)[0]
            sites.extend(struct.pack("<4I", offset, opcode, value, bases[ordinal - 1]))
        for offset, opcode in flags:
            if original[offset] != opcode:
                raise ValueError("relocation changes carry operation")
            for cf in (0, 1):
                sites.extend(struct.pack("<4I", offset, opcode, cf, bases[ordinal - 1]))
        for offset, opcode, disp in branches:
            if original[offset : offset + 2] != bytes([opcode, disp]):
                raise ValueError("relocation changes short branch")
            for zf in (0, 1):
                sites.extend(struct.pack("<4I", offset, opcode, disp | (zf << 8), bases[ordinal - 1]))
        for offset, m, disp in loads:
            encoded = bytes([0x8B, m, disp]) if m >> 6 == 1 else bytes([0x8B, m])
            if original[offset : offset + len(encoded)] != encoded:
                raise ValueError("relocation changes MOV operand")
            sites.extend(struct.pack("<4I", offset, 0x8B, m | (disp << 8), bases[ordinal - 1]))
    vector_file = folder / "vectors.bin"
    with vector_file.open("wb") as stream:
        subprocess.run([folder / "oracle"], input=sites, stdout=stream, check=True)
    subprocess.run([folder / "replay", signed, vector_file, "--all"], check=True)
    return len(entries), len(cross), len(flags), len(branches), len(loads)


def main(args):
    out = args.output.resolve()
    out.mkdir()
    fat = runpy.run_path(str(HERE.parents[1] / "firmware/native/net-fat.py"))["Fat"](
        args.disk.read_bytes()
    )
    signer = HERE.parent / "modules/p4/sign.py"
    public = bytes(map(int, (args.key_dir / "public.h").read_text().strip().split(",")))
    verify = runpy.run_path(str(HERE.parent / "modules/p4/le_verify.py"))["verify"]
    totals = Counter()
    sites = 0
    vectors = 0
    with (
        tempfile.TemporaryDirectory() as tmp,
        (out / "objects.tsv").open("w") as stream,
    ):
        folder = Path(tmp)
        subprocess.run(
            [
                "cc",
                "-O1",
                "-std=gnu17",
                "-I",
                args.tiny386,
                HERE / "le-x86-moves.c",
                "-o",
                folder / "oracle",
            ],
            check=True,
        )
        subprocess.run(
            ["cc", "-O2", HERE / "le-replay.c", "-o", folder / "replay"], check=True
        )
        index = csv.writer(stream, delimiter="\t")
        index.writerow(
            [
                "guest file",
                "member",
                "object",
                "guest bytes",
                "module",
                "package bytes",
                "sites",
                "cross MOV",
                "carry",
                "short zero branch",
                "MOV r32,r/m32",
                "result",
            ]
        )
        for path in sorted(fat.files()):
            original = fat.read(path)
            if len(original) < 64 or original[:2] != b"MZ":
                continue
            offset = struct.unpack_from("<I", original, 60)[0]
            header = struct.unpack_from("<H", original, 8)[0] * 16
            relocations = struct.unpack_from("<H", original, 24)[0]
            if (
                relocations < 64
                or not 64 <= header <= offset
                or original[offset : offset + 2] not in (b"LE", b"W3")
            ):
                continue
            try:
                entries = modules(original)
            except ValueError as exc:
                totals[str(exc)] += 1
                index.writerow([path, "", "", 0, "", 0, 0, 0, 0, 0, 0, str(exc)])
                continue
            for name, img in entries.items():
                for ordinal, obj in enumerate(img.objects, 1):
                    if not obj.code32:
                        continue
                    label = [path, name, ordinal, len(obj.data)]
                    try:
                        packet = payload(original, name, ordinal, 1, args.prefix)
                    except ValueError as exc:
                        totals[str(exc)] += 1
                        index.writerow([*label, "", 0, 0, 0, 0, 0, 0, str(exc)])
                        continue
                    dest = out / f"b{sum(totals.values()) + 1:07x}.bin"
                    raw = folder / "raw.bin"
                    raw.write_bytes(packet)
                    subprocess.run(
                        [sys.executable, signer, args.key_dir, raw, dest], check=True
                    )
                    verify(dest.read_bytes(), public)
                    mov, cross, carry, branches, loads = compare(img, ordinal, dest, folder)
                    n = mov + carry + branches + loads
                    sites += n
                    vectors += 2 * (mov + loads) + 4 * (carry + branches)
                    totals["verified"] += 1
                    index.writerow(
                        [
                            *label,
                            dest.name,
                            dest.stat().st_size,
                            n,
                            cross,
                            carry,
                            branches,
                            loads,
                            "verified",
                        ]
                    )
    if not sites:
        raise ValueError("no original/RV32 comparisons")
    print(dict(totals), "sites", sites, "original x86 comparisons", vectors)


if __name__ == "__main__":
    cli = argparse.ArgumentParser()
    for name in ("disk", "tiny386", "key_dir", "output"):
        cli.add_argument(name, type=Path)
    cli.add_argument("--prefix", default="riscv32-esp-elf-")
    main(cli.parse_args())
