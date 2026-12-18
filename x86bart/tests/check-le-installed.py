import argparse
import filecmp
import os
import re
import runpy
import shutil
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
BART = HERE.parent
ROOT = BART.parent


def run_guest(host, disk, native, key, work, module, replacement=None, *, dump=False):
    work.mkdir()
    folder = work / "modules"
    folder.mkdir()
    if module:
        (folder / "bvmm.bin").write_bytes(module)
    shutil.copyfile(disk, work / "windows.img")
    args = [
        host,
        "--bios",
        native / "bios.bin",
        "--vga-bios",
        native / "vgabios.bin",
        "--disk",
        "windows.img",
        "--keyboard",
        "de",
        "--boot",
        "disk",
        "--after-line",
        "C:\\>",
        "--type",
        "win\r",
        "--run-for",
        "36",
        "--screenshot",
        "manager.ppm",
    ]
    if dump:
        args.extend(["--dump-memory", "memory.bin"])
    env = dict(os.environ, BART_LE_PUBLIC_KEY=str(key / "public.h"))
    if replacement:
        (work / "next.bin").write_bytes(replacement)
        env["BART_LE_HOT_UPDATE"] = "1"
    with (work / "log").open("w") as stream:
        subprocess.run(
            args,
            cwd=work,
            env=env,
            stdout=stream,
            stderr=subprocess.STDOUT,
            timeout=240,
            check=True,
        )
    text = (work / "log").read_text()
    if "RUN completed:" not in text or "Frame: BIOS_mode=12" not in text:
        raise ValueError(f"{work.name} guest did not reach Windows graphics")
    retired = re.findall(r"BART LE32 original-object-retired=(\d+)", text)
    native = re.findall(r"BART LE32 retired=(\d+)", text)
    if len(retired) != 1 or int(retired[0]) == 0:
        raise ValueError(
            "use a host built with the independently located --le-reference range"
        )
    if replacement:
        removed = re.findall(r"BART LE32 remove native=(\d+) object=(\d+)", text)
        if (
            len(removed) != 1
            or not native
            or native[-1] != removed[0][0]
            or int(retired[0]) <= int(removed[0][1])
            or "generation=2 mode=LE32" not in text
        ):
            raise ValueError("update and removal did not preserve interpreter progress")
    return int(retired[0]), int(native[-1]) if native else 0


def check(args):
    work, native, host, disk = (
        p.resolve() for p in (args.output, args.native, args.host, args.disk)
    )
    work.mkdir()
    fat = runpy.run_path(str(ROOT / "firmware/native/net-fat.py"))["Fat"]
    source = fat(disk.read_bytes()).read(args.guest_file)
    exe = work / Path(args.guest_file).name
    exe.write_bytes(source)
    key = work / "key"
    signed = work / "bvmm.bin"
    signer = BART / "modules/p4/sign.py"
    subprocess.run([sys.executable, signer, key], check=True)

    def build(executable, generation, dest):
        raw = dest.with_suffix(".payload")
        subprocess.run(
            [
                sys.executable,
                BART / "tools/le_module.py",
                executable,
                raw,
                "--member",
                args.member,
                "--object",
                str(args.object),
                "--prefix",
                args.prefix,
                "--generation",
                str(generation),
            ],
            check=True,
        )
        subprocess.run([sys.executable, signer, key, raw, dest], check=True)
        return dest.read_bytes()

    packet = build(exe, 1, signed)
    original = run_guest(
        host, disk, native, key, work / "original", None, dump=args.check_binding or args.check_memory
    )
    installed = run_guest(host, disk, native, key, work / "installed", packet, dump=args.check_memory)
    if original[0] != installed[0] or original[1] or not installed[1]:
        raise ValueError("original and installed object retirement comparison failed")
    if args.check_memory:
        original_ram = work / "original/memory.bin"
        size = original_ram.stat().st_size
        if not size or not filecmp.cmp(original_ram, work / "installed/memory.bin", shallow=False):
            raise ValueError("original and installed guest RAM differ")
        print("matched guest RAM bytes", size)
    replay = work / "replay"
    subprocess.run(["cc", "-O2", HERE / "le-replay.c", "-o", replay], check=True)
    subprocess.run([replay, signed, work / "original/le-original.bin"], check=True)
    if args.branch_fault:
        if not re.search(
            r"native-branches fallthrough=[1-9]\d* taken=[1-9]\d*",
            (work / "installed/log").read_text(),
        ):
            raise ValueError("both installed branch outcomes required for this fixture")
        fault = work / "branch-fault"
        subprocess.run(
            ["cc", "-O1", "-std=gnu17", "-I", native / "_deps/tiny386-src",
             HERE / "le-branch-fault.c", "-o", fault],
            check=True,
        )
        subprocess.run([fault, signed], check=True)
    if args.check_binding:
        observed = runpy.run_path(str(HERE / "le-binding.py"))["bindings"](
            packet,
            (work / "original/le-original.bin").read_bytes(),
            (work / "original/memory.bin").read_bytes(),
        )
        for off, (target, pos) in observed.items():
            print(f"original x86 source +{off:#x} verifies target base {target:#x}")
        changes = {"source": 16, "target": 32}
        for name, delta in changes.items():
            bad = bytearray(packet[80:])
            for _, pos in observed.values():
                bad[pos - 80 + delta] ^= 1
            invalid = work / f"{name}.payload"
            invalid.write_bytes(bad)
            module = work / f"b{name}.bin"
            subprocess.run([sys.executable, signer, key, invalid, module], check=True)
            lane = work / f"{name}-changed"
            total, n = run_guest(host, disk, native, key, lane, module.read_bytes())
            stats = re.findall(
                r"BART LE32 carry=(\d+) cross=(\d+)", (lane / "log").read_text()
            )
            baseline = re.findall(
                r"BART LE32 carry=(\d+) cross=(\d+)",
                (work / "installed/log").read_text(),
            )
            if (
                not stats
                or not baseline
                or total != original[0]
                or n != installed[1] - int(baseline[-1][1])
                or int(baseline[-1][1]) <= 0
                or stats[-1] != (baseline[-1][0], "0")
            ):
                raise ValueError(
                    f"{name} change did not restore original x86 for the cross-object sites"
                )
    if args.compare_only:
        print(
            args.guest_file,
            args.member,
            args.object,
            "object instructions",
            original[0],
            "native",
            installed[1],
        )
        return
    samples = (work / "original/le-original.bin").read_bytes()
    obj = runpy.run_path(str(BART / "tools/le.py"))["modules"](source)[
        args.member
    ].objects[args.object - 1]

    def changed_input():
        holes = {i for fix in obj.fixups for i in range(fix.offset, fix.offset + 4)}
        records = runpy.run_path(str(HERE / "le-binding.py"))["samples"]
        for sample in records(samples):
            off, op, imm = sample[:3]
            witness = obj.data[off : off + 32]
            if (
                not 0xB8 <= op <= 0xBF
                or len(witness) != 32
                or witness[:5] != struct.pack("<BI", op, imm)
                or not holes.isdisjoint(range(off, off + 5))
            ):
                continue
            at = source.find(witness)
            if at < 0 or source.find(witness, at + 1) != -1:
                continue
            updated = bytearray(source)
            updated[at + 1] ^= 1
            return updated
        raise ValueError("no directly stored observed literal MOV")

    changed = work / "updated.exe"
    changed.write_bytes(changed_input())
    replacement = build(changed, 2, work / "bvmm-g2.bin")

    def instructions(blob):
        table = struct.unpack_from("<I", blob, 80 + 32)[0] - 0x4A000000
        return blob[80 + 256 : 80 + table]

    if instructions(packet) == instructions(replacement):
        raise ValueError("the updated native translation did not change")
    stale = bytearray(packet[80:])
    stale[154] ^= 1
    raw = work / "stale.payload"
    raw.write_bytes(stale)
    stale_file = work / "stale.bin"
    subprocess.run([sys.executable, signer, key, raw, stale_file], check=True)
    lanes = {
        "damaged": packet[:-1] + bytes([packet[-1] ^ 1]),
        "stale": stale_file.read_bytes(),
        "updated": replacement,
        "lifecycle": packet,
    }
    totals = {"original": original, "installed": installed}
    for name, blob in lanes.items():
        totals[name] = run_guest(
            host,
            disk,
            native,
            key,
            work / name,
            blob,
            replacement if name == "lifecycle" else None,
        )
    for name, (count, n) in totals.items():
        print(name, "object instructions", count, "native", n, flush=True)
    if (
        len({value[0] for value in totals.values()}) != 1
        or any(totals[lane][1] for lane in ["original", "damaged", "stale"])
        or not 0 < totals["updated"][1] < totals["installed"][1]
    ):
        raise ValueError("interpreter/installed retirement comparison failed")
    print("screens", *(str(work / name / "manager.ppm") for name in totals))


if __name__ == "__main__":
    cli = argparse.ArgumentParser()
    for arg in ("host", "native", "disk", "output"):
        cli.add_argument(arg, type=Path)
    cli.add_argument("--guest-file", default="WINDOWS/SYSTEM/WIN386.EXE")
    cli.add_argument("--member", default="WIN386")
    cli.add_argument("--object", type=int, default=1)
    cli.add_argument("--compare-only", action="store_true")
    cli.add_argument("--check-binding", action="store_true")
    cli.add_argument("--branch-fault", action="store_true")
    cli.add_argument("--check-memory", action="store_true")
    cli.add_argument("--prefix", default="riscv32-esp-elf-")
    check(cli.parse_args())
