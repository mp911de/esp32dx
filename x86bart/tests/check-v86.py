import argparse
import re
import runpy
import shutil
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FAT = runpy.run_path(str(ROOT / "firmware/native/net-fat.py"))["Fat"]
EMM = b"DEVICE=C:\\DOS\\EMM386.EXE NOEMS\r\n"
F10, Y = 68, 21


def replace(image, name, payload):
    entry = next(o for o in range(image.root, image.start, 32) if image.data[o : o + 11] == name)
    cluster = struct.unpack_from("<H", image.data, entry + 26)[0]
    if len(payload) > image.cluster_size:
        raise SystemExit(f"{name.decode()} does not fit one cluster")
    offset = image.start + (cluster - 2) * image.cluster_size
    image.data[offset : offset + image.cluster_size] = payload.ljust(image.cluster_size, b"\0")
    struct.pack_into("<I", image.data, entry + 28, len(payload))


def disk(data, emm):
    image = FAT(data)
    config = image.read("CONFIG.SYS")
    if b"EMM386" in config.upper():
        raise SystemExit("the disk loads EMM386 already")
    if emm:
        replace(image, b"CONFIG  SYS", config.rstrip(b"\x1a\r\n") + b"\r\n" + EMM)
    image.add("TRIAL.BAT", b"@ECHO OFF\r\nWOLF3D tedlevel 0 normal nowait\r\nECHO ALL-RETURNED\r\n")
    return image.data


def guest(args, work, emm):
    folder = work / ("emm386" if emm else "plain")
    (folder / "modules").mkdir(parents=True)
    built = args.module / "gen"
    subprocess.run([sys.executable, "-B", args.tree / "x86bart/modules/host.py", built, built / "module/module.bin", folder / "modules/bm.bin"], check=True, capture_output=True)
    shutil.copyfile(args.module / "bm.bin", folder / "modules/bm.bin")
    (folder / "disk.img").write_bytes(disk(args.disk.read_bytes(), emm))
    keys = []
    for at, code in ((args.play_ms, F10), (args.play_ms + 200, -F10), (args.play_ms + 3000, Y), (args.play_ms + 3200, -Y)):
        keys += ["--at-ms", str(at), "--key-events", str(code)]
    done = subprocess.run([str(a) for a in [args.host / "esp386dx", "--bios", args.native / "bios.bin", "--vga-bios", args.native / "vgabios.bin",
                                            "--disk", "disk.img", "--boot", "disk", "--keyboard", "de", "--after-line", "C:\\>", "--type", "TRIAL\r",
                                            *keys, "--expect-line", "C:\\>", "--timeout", "200", "--screenshot", "end.ppm"]],
                          cwd=folder, capture_output=True, timeout=270)
    log = done.stdout.decode("latin-1") + done.stderr.decode("latin-1")
    screen = re.search(r"^Guest text screen:\n(.*?)^CPU at capture:", log, re.M | re.S)
    return {
        "exit": done.returncode,
        "screen": screen[1] if screen else "",
        "active": len(re.findall(r"^BART active ", log, re.M)),
        "native": sum(map(int, re.findall(r"^BART us=.* native=(\d+) ", log, re.M))),
        "vm": "VM_seen=1" in log,
    }


def main():
    parser = argparse.ArgumentParser(description="With EMM386 loaded no native code runs, and Wolf3D behaves as without it")
    parser.add_argument("--host", required=True, type=Path, help="module host from modules/build.py --mac")
    parser.add_argument("--native", required=True, type=Path, help="folder with bios.bin and vgabios.bin")
    parser.add_argument("--module", required=True, type=Path, help="translate-mov.py work folder of WOLF3D.EXE, with bm.bin and gen")
    parser.add_argument("--disk", required=True, type=Path, help="DOS disk with WOLF3D and C:\\DOS\\EMM386.EXE")
    parser.add_argument("--tree", type=Path, default=ROOT, help="source tree the host was built from")
    parser.add_argument("--play-ms", type=int, default=90000, help="guest time at which to quit the game")
    args = parser.parse_args()
    for key in ("host", "native", "module", "disk", "tree"):
        setattr(args, key, getattr(args, key).resolve())
    with tempfile.TemporaryDirectory() as folder:
        with ThreadPoolExecutor(2) as pool:
            plain, emm = pool.map(lambda e: guest(args, Path(folder), e), (False, True))
    for name, run in (("plain", plain), ("emm386", emm)):
        print(f"{name:7} exit {run['exit']}, V86 {'seen' if run['vm'] else 'not seen'}, module activations {run['active']}, native instructions {run['native']}")
    claims = (
        ("both runs return to DOS", not plain["exit"] and not emm["exit"] and "ALL-RETURNED" in plain["screen"] and "ALL-RETURNED" in emm["screen"]),
        ("native code runs without EMM386", plain["active"] and plain["native"] and not plain["vm"]),
        ("the EMM386 run is in virtual 8086 mode", emm["vm"]),
        ("no native code with EMM386", not emm["active"] and not emm["native"]),
        ("the screen text is the same", plain["screen"] and plain["screen"] == emm["screen"]),
    )
    for claim, holds in claims:
        print(f"{'ok  ' if holds else 'FAIL'} {claim}")
    if plain["screen"] != emm["screen"]:
        print("--- plain\n" + plain["screen"] + "--- emm386\n" + emm["screen"], end="")
    return not all(holds for _, holds in claims)


if __name__ == "__main__":
    sys.exit(main())
