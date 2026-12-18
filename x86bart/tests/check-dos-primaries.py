import argparse
import csv
import hashlib
import os
import re
import runpy
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
BART = HERE.parent
FAT = runpy.run_path(str(BART.parent / "firmware/native/net-fat.py"))["Fat"]
GRAPHICS = {
    "WINDOWS/SYSTEM/WIN386.EXE": ("win", "Programm-Manager", "Autostart"),
    "WINDOWS/WINHELP.EXE": (r"c:\windows\winhelp.exe", "Windows Hilfe", "Lesezeichen"),
}


def primary(data):
    if len(data) < 64 or data[:2] != b"MZ":
        return None
    secondary = struct.unpack_from("<I", data, 60)[0]
    kind = data[secondary : secondary + 2]
    if kind not in (b"NE", b"W3"):
        return None
    last, pages, nr, header = struct.unpack_from("<4H", data, 2)
    ip, cs, table = struct.unpack_from("<3H", data, 20)
    end = min((pages - 1) * 512 + (last or 512), secondary)
    if (
        not (64 <= table <= header * 16 < end <= len(data))
        or table + 4 * nr > header * 16
    ):
        raise ValueError("invalid MZ primary")
    segments = (
        struct.unpack_from("<H", data, secondary + 28)[0] if kind == b"NE" else None
    )
    return (cs, ip, data[table : table + 4 * nr], data[header * 16 : end]), segments


def run_guest(args, directory, image, command, package, graphics):
    directory.mkdir()
    folder = directory / "modules"
    folder.mkdir()
    if package:
        (folder / package.name).write_bytes(package.read_bytes())
    disk = directory / "disk.img"
    disk.write_bytes(image)
    stop = (
        ["--run-for", "43"]
        if graphics
        else ["--expect-line", "ALL-RETURNED", "--timeout", "60"]
    )
    with (directory / "log").open("w") as stream:
        subprocess.run(
            [
                args.host if package else args.native / "esp386dx-native",
                "--bios",
                args.native / "bios.bin",
                "--vga-bios",
                args.native / "vgabios.bin",
                "--disk",
                disk,
                "--boot",
                "disk",
                "--keyboard",
                "de",
                "--after-line",
                "C:\\>",
                "--type",
                command + "\r",
                *stop,
                "--screenshot",
                "end.ppm",
            ],
            cwd=directory,
            env=dict(os.environ, BART_LE_PUBLIC_KEY=str(args.key / "public.h")),
            stdout=stream,
            stderr=subprocess.STDOUT,
            timeout=360,
            check=True,
        )
    if not package:
        return 0
    log = (directory / "log").read_text()
    steps = re.findall(r"^SIGNED RV32 completed=(\d+) fallback=(\d+)$", log, re.MULTILINE)
    comparisons = re.findall(
        r"^VERIFY .*? good (\d+) bad (\d+) .*? faults different (\d+).*?; flag differences(.*)$",
        log,
        re.MULTILINE,
    )
    if (
        len(steps) != 1
        or not comparisons
        or any(int(bad) or int(fault) or flags for _, bad, fault, flags in comparisons)
    ):
        raise ValueError(f"{directory}: incomplete exact x86 comparison")
    good, refused = map(int, steps[0])
    if not good or sum(int(n) for n, *_ in comparisons) != good + refused:
        raise ValueError(
            f"{directory}: signed RV32 execution count differs from x86 comparisons"
        )
    return good


def check(args):
    out = args.output
    out.mkdir()
    source = FAT(args.disk.read_bytes())
    gui = FAT(args.graphics_disk.read_bytes())
    groups = {}
    for path in sorted(source.files()):
        data = source.read(path)
        result = primary(data)
        if result is not None:
            contract, segments = result
            groups.setdefault(contract, []).append(
                (path, hashlib.sha256(data).hexdigest(), segments)
            )
    runner = out / "record.com"
    subprocess.run(
        ["nasm", "-f", "bin", HERE / "dos-exec.asm", "-o", runner], check=True
    )
    flags = out / "cflags"
    flags.write_text("-march=rv32i\n-mabi=ilp32\n")
    with (out / "paths.tsv").open("w") as report:
        rows = csv.writer(report, delimiter="\t")
        rows.writerow(
            [
                "path",
                "file sha256",
                "NE segments",
                "group",
                "CS:IP",
                "primary B",
                "relocations",
                "native group commits",
                "termination",
                "exit",
                "observation",
            ]
        )
        for i, ((cs, ip, relocs, body), members) in enumerate(groups.items(), 1):
            name = f"g{i:02}"
            d = out / name
            d.mkdir()
            first = members[0][0]
            exe, package = d / "input.exe", d / ("b" + name + ".bin")
            exe.write_bytes(source.read(first))
            subprocess.run(
                [
                    sys.executable,
                    BART / "tools/translate-mov.py",
                    exe,
                    package,
                    "--dos-primary",
                    "--qgen",
                    args.qgen,
                    "--bios",
                    args.bios,
                    "--flags",
                    flags,
                    "--key-dir",
                    args.key,
                ],
                check=True,
            )
            visual = GRAPHICS.get(first)
            if visual:
                if len(members) != 1 or gui.read(first) != exe.read_bytes():
                    raise ValueError(f"{first} graphics image identity")
                image, command = gui.data, visual[0]
            else:
                disk = FAT(source.data)
                disk.add("RECORD.COM", runner.read_bytes())
                batch = ["@echo off"]
                for j, (path, _, _) in enumerate(members):
                    guest = path.replace("/", "\\")
                    batch.append(f"RECORD C:\\{guest} > O{j:03}.TXT")
                batch.append("echo ALL-RETURNED")
                disk.add("TRIAL.BAT", ("\r\n".join(batch) + "\r\n").encode())
                image, command = disk.data, "TRIAL"
            for lane, mod in (("x86", None), ("rv32", package)):
                count = run_guest(args, d / lane, image, command, mod, visual)
            if visual:
                for lane in ("x86", "rv32"):
                    text = subprocess.check_output(
                        [args.native / "read-text", d / lane / "end.ppm"], text=True
                    )
                    (d / lane / "ocr.txt").write_text(text)
                    if any(label not in text for label in visual[1:]):
                        raise ValueError(f"{first} missing application screen")
                rows.writerow(
                    [
                        first,
                        members[0][1],
                        members[0][2],
                        name,
                        f"{cs:04x}:{ip:04x}",
                        len(body),
                        len(relocs) // 4,
                        count,
                        "",
                        "",
                        " / ".join(visual[1:]),
                    ]
                )
            else:
                disks = [
                    FAT((d / lane / "disk.img").read_bytes())
                    for lane in ("x86", "rv32")
                ]
                exits = [disk.read("STATUS.BIN") for disk in disks]
                if exits[0] != exits[1] or len(exits[0]) != 2 * len(members):
                    raise ValueError(f"{name} DOS termination mismatch")
                for j, (path, digest, segments) in enumerate(members):
                    prints = [disk.read(f"O{j:03}.TXT") for disk in disks]
                    if not prints[0] or prints[0] != prints[1]:
                        raise ValueError(f"{path} stdout mismatch")
                    output = f"O{j:03}.TXT"
                    (d / output).write_bytes(prints[0])
                    exit_code, termination = exits[0][2 * j : 2 * j + 2]
                    rows.writerow(
                        [
                            path,
                            digest,
                            segments,
                            name,
                            f"{cs:04x}:{ip:04x}",
                            len(body),
                            len(relocs) // 4,
                            count,
                            termination,
                            exit_code,
                            output,
                        ]
                    )
            print(
                name, len(members), "paths,", count, "signed RV32 commits", flush=True
            )


if __name__ == "__main__":
    cli = argparse.ArgumentParser(
        description="Check installed NE and W3 DOS primaries against original DOS"
    )
    for option in (
        "disk",
        "graphics-disk",
        "native",
        "host",
        "qgen",
        "bios",
        "key",
        "output",
    ):
        cli.add_argument("--" + option, required=True, type=lambda s: Path(s).resolve())
    check(cli.parse_args())
