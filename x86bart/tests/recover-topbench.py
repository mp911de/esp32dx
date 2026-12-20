import os
import re
import shutil
import subprocess
import sys

from legacy_capture import prepare

here, media, work, runner = prepare("topbench", "perf.img")

for scene in ("menu", "loop", "disk2"):
    folder = work / "run" / scene
    folder.mkdir(parents=True)
    shutil.copyfile(media / "perf.img", folder / "perf.img")
    cmd = [
        runner,
        "--bios",
        media / "bios.bin",
        "--vga-bios",
        media / "vgabios.bin",
        "--fpu",
        "off",
        "--floppy",
        "perf.img",
        "--boot",
        "floppy",
    ]
    if scene == "disk2":
        shutil.copyfile(media / "plain.img", folder / "disk.img")
        cmd += ["--disk", "disk.img"]
    if scene != "menu":
        cmd += [
            "--after",
            "A quick explanation",
            "--key-events",
            "1,-1",
            "--after",
            "A:\\>",
            "--type",
            "topbench -l\r",
        ]
    cmd += ["--run-for", "60", "--dump-memory", "mem.bin", "--screenshot", "end.ppm"]
    with (folder / "log").open("w") as log:
        subprocess.run(
            cmd,
            cwd=folder,
            stdout=log,
            stderr=subprocess.STDOUT,
            timeout=240,
            check=True,
        )
    screen = (folder / "end.ppm.txt").read_text()
    expected = "A quick explanation" if scene == "menu" else r"Iteration #0*[1-9]\d*.*Score:\s+[1-9]\d*"
    if not re.search(expected, screen):
        sys.exit(f"{scene}: missing {expected}")
    ram = (folder / "mem.bin").read_bytes()
    (psp,) = (
        p
        for p in range(16, 0xA0000, 16)
        if ram[p - 8 : p + 2] == b"TOPBENCH\xcd\x20"
        and int.from_bytes(ram[p - 15 : p - 13], "little") == p // 16
    )
    base = psp + 256
    print(scene, hex(base), flush=True)
    if base != (0x21F60 if scene == "disk2" else 0x21E90):
        sys.exit("Guest load does not match the legacy seed ranges")

subprocess.run(
    [
        sys.executable,
        "-B",
        here / "replay-scenes.py",
        "top",
        "--runner",
        runner,
        "--output",
        work,
    ],
    check=True,
)
(work / "bad.txt").write_text("0x21e96464\n0x21e9647f\n")
(work / "hot.txt").touch()
subprocess.run(
    ["bash", here.parent / "qgen/topbench-gen.sh"],
    env=dict(os.environ, WORK=str(work)),
    check=True,
)
