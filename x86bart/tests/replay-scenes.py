import argparse
import re
import runpy
import shlex
import shutil
import statistics
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

root = Path(__file__).resolve().parents[2]
media = root / "software/.bart-corpus-v1"
PF, CAT, TOP, WOLF_PLAIN, WOLF_EMM = CASES = "pf", "cat", "top", "wolf-plain", "wolf-emm"
parser = argparse.ArgumentParser()
parser.add_argument("case", choices=CASES)
parser.add_argument("--runner", type=Path, default=root / "firmware/build/native/esp386dx-native")
parser.add_argument("--output", type=Path, default=root / "firmware/build/bart-corpus")
args = parser.parse_args()
case = args.case
parent = args.output.resolve()
parent.mkdir(exist_ok=True, parents=True)
out = Path(tempfile.mkdtemp(prefix=case + "-", dir=parent))
print(out, flush=True)
disk = out / "disk.img"
cmd = [
    str(args.runner.resolve()),
    "--bios",
    str(media / "bios.bin"),
    "--vga-bios",
    str(media / "vgabios.bin"),
    "--fpu",
    "off",
]
if case == TOP:
    shutil.copyfile(media / "perf.img", disk)
    cmd += [
        "--floppy",
        str(disk),
        "--boot",
        "floppy",
        "--after",
        "A quick explanation",
        "--key-events",
        "108,-108",
        "--after",
        "Benchmark your machine realtime",
        "--key-events",
        "28,-28",
        "--after",
        "Continuously benchmarks your system",
        "--key-events",
        "28,-28",
    ]
    for i in range(7):
        cmd += ["--at-ms", str(50000 + 2000 * i), "--capture", f"score{i}.ppm"]
    cmd += ["--at-ms", "64000", "--key-events", "1,-1", "--run-for", "70"]
else:
    shutil.copyfile(media / ("emm.img" if case == WOLF_EMM else "plain.img"), disk)
    cmd += ["--disk", str(disk), "--boot", "disk", "--keyboard", "de"]
    prompt = ["--after-line", "C:\\>"]
    if case == PF:
        cmd += prompt + [
            "--type",
            "pftest\r",
            "--expect",
            "PFTEST DONE",
            "--timeout",
            "90",
            "--dump-memory",
            "ram.bin",
        ]
    elif case == CAT:
        floppy = out / "game.img"
        floppy_volume = runpy.run_path(str(root / "firmware/native/net-fat.py"))["Fat"](
            (media / "wolf-fd.img").read_bytes()
        )
        floppy_volume.add("CAT.EXE", (root / "software/alleycat/cat.exe").read_bytes())
        floppy.write_bytes(floppy_volume.data)
        cmd += (
            [
                "--floppy",
                str(floppy),
                "--after",
                "MODE Codeseite Ausw",
                "--capture",
                "boot.ppm",
            ]
            + prompt
            + [
                "--type",
                "copy a:\\cat.exe c:\\cat.exe\rcat\r",
                "--after-tone",
                "3255",
                "--capture",
                "title.ppm",
                "--after-tone",
                "1627",
                "--key-events",
                "57,-57",
                "--after-pixel",
                "348,52,a800a8",
                "--type",
                "n",
                "--after-pixel",
                "190,166,a800a8",
                "--type",
                "k",
                "--after-pixel",
                "401,373,a800a8",
                "--capture",
                "instructions.ppm",
                "--after-pixel",
                "232,374,a800a8",
                "--key-events",
                "57,-57",
                "--after-pixel",
                "56,408,000000",
                "--capture",
                "started.ppm",
                "--after-pixel",
                "56,408,000000",
                "--key-events",
                "106",
                "--delay-ms",
                "0",
                "--after-pixel",
                "304,408,000000",
                "--capture",
                "right.ppm",
                "--after-pixel",
                "304,408,000000",
                "--key-events",
                "-106,105",
                "--delay-ms",
                "0",
                "--after-pixel",
                "176,408,000000",
                "--capture",
                "left.ppm",
                "--after-pixel",
                "176,408,000000",
                "--key-events",
                "-105,103",
                "--delay-ms",
                "0",
                "--after-pixel",
                "178,356,000000",
                "--capture",
                "jump.ppm",
                "--after-pixel",
                "378,412,a8a8a8",
                "--capture",
                "dog.ppm",
                "--run-for",
                "90",
                "--wav",
                "play.wav",
            ]
        )
    else:
        floppy = out / "wolf-fd.img"
        shutil.copyfile(media / "wolf-fd.img", floppy)
        cmd += (
            ["--floppy", str(floppy), "--wav", "play.wav", "--sound-trace", "sound.csv"]
            + prompt
            + [
                "--type",
                "a:\r",
                "--after-line",
                "A:\\>",
                "--type",
                "wolf3d tedlevel 0 normal nowait\r",
                "--at-ms",
                "150000",
                "--capture",
                "still.ppm",
                "--at-ms",
                "150100",
                "--key-events",
                "77",
                "--at-ms",
                "150300",
                "--capture",
                "first.ppm",
                "--at-ms",
                "156000",
                "--capture",
                "turn.ppm",
                "--at-ms",
                "156100",
                "--key-events",
                "-77",
                "--at-ms",
                "158000",
                "--capture",
                "released.ppm",
                "--at-ms",
                "160000",
                "--capture",
                "idle.ppm",
                "--run-for",
                "161",
            ]
        )
cmd += ["--screenshot", "end.ppm"]
(out / "command.txt").write_text(shlex.join(cmd) + "\n")
started = time.perf_counter()
with (out / "run.log").open("w") as log:
    run = subprocess.run(
        cmd, cwd=out, stdout=log, stderr=subprocess.STDOUT, timeout=240, check=False
    )
elapsed = time.perf_counter() - started
print(
    f"{case}: {elapsed:.3f}s host wall time, runner exit {run.returncode}", flush=True
)
if case in (WOLF_PLAIN, WOLF_EMM):
    from PIL import Image

    modes = {
        name: mode
        for mode, name in re.findall(
            r"^CPU at capture: CR0=\w+ VM=(\d+)\nFrame:[^\n]*\nScreenshot: (\w+)\.ppm$",
            (out / "run.log").read_text(),
            re.MULTILINE,
        )
    }
    if not modes and run.returncode:
        sys.exit(run.returncode)
    positions = []
    for frame in ("still", "first", "turn", "released", "idle"):
        if modes.get(frame) != ("1" if case == WOLF_EMM else "0"):
            raise ValueError(
                f"{case}: unexpected guest mode for {frame}: {modes.get(frame)}"
            )
        with Image.open(out / (frame + ".ppm")) as img:
            xs = []
            for x in range(120, 600):
                red, green, blue = img.getpixel((x, 185))
                if red < 10 and green > 75 and blue >= 65 and abs(green - blue) < 20:
                    xs.append(x)
            positions.append((min(xs), max(xs)))
    print(
        "Door edges (still, turning early and late, released, idle)",
        positions,
        flush=True,
    )
    if (
        positions[1][0] >= positions[0][0]
        or positions[2] == positions[1]
        or positions[3] != positions[4]
    ):
        raise ValueError(
            f"{case}: the door did not move left on Right and stop on release"
        )
if run.returncode:
    sys.exit(run.returncode)
if case == CAT:
    subprocess.run(
        [
            sys.executable,
            "-B",
            str(root / "firmware/native/claims.py"),
            str(root / "firmware/native/alleycat.claims"),
            str(out),
            str(root / "firmware/build/native/read-text"),
        ],
        check=True,
    )
elif case == TOP:
    scores = []
    for i in range(7):
        snapshot = (out / f"score{i}.ppm.txt").read_text()
        match = re.search(
            r"^ SCORE:\s+(\d+)\s+MemTest:\s+MemEA:\s+Opcodes:\s+VidMem:\s+3DGames:\s+Total:\s*\n((?:\s*\d+ µsec){6})",
            snapshot,
            re.MULTILINE,
        )
        if not match:
            raise ValueError(f"Missing current score or timings in score{i}")
        scores.append(int(match[1]))
    if "Benchmark your machine realtime" not in (out / "end.ppm.txt").read_text():
        raise ValueError("ESC did not return to the menu")
    print("Scores", scores, "median", statistics.median(scores))
elif case == PF:
    fat = runpy.run_path(str(root / "firmware/native/net-fat.py"))["Fat"](
        disk.read_bytes()
    )
    program = fat.read("PFTEST.COM")
    ram = (out / "ram.bin").read_bytes()
    candidates = [
        addr
        for addr in range(0x100, 0xA0000, 16)
        if ram[addr : addr + 64] == program[:64]
        and ram[addr - 256 : addr - 254] == b"\xcd\x20"
        and struct.unpack_from("<H", ram, addr - 271)[0] == (addr - 256) // 16
    ]
    (base,) = candidates
    nlog = struct.unpack_from("<I", ram, base + 0x6FC)[0]
    words = struct.unpack_from("<17H", ram, base + 0x700)
    if (
        nlog != 8
        or words[-1] != 0x55
        or "CS=0008 IP=0000053D" not in (out / "run.log").read_text()
    ):
        raise ValueError("Unexpected PFTEST terminal state")
    records = [
        struct.unpack_from("<8I", ram, base + 0x730 + i * 32) for i in range(nlog)
    ]
    if not all(r[0] == 14 for r in records):
        raise ValueError("Unexpected fault vector")
    report = "result words: " + " ".join(f"{w:04x}" for w in words) + "\n"
    report += "".join(" ".join(f"{w:08x}" for w in record) + "\n" for record in records)
    (out / "results.txt").write_text(report)
    print(report)
    if report != (Path(__file__).parent / "pf/reference.txt").read_text():
        raise ValueError(f"PFTEST result words or fault records differ, see {out}")
