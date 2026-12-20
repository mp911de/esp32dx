import os
import runpy
import shutil
import subprocess
import sys
from pathlib import Path

from PIL import Image

from legacy_capture import prepare


def check_turn(folder):
    edges = []
    for frame in ("a", "b", "c"):
        with Image.open(folder / f"{frame}.ppm") as image:
            door = []
            for x in range(120, 600):
                r, g, b = image.getpixel((x, 185))
                if r < 10 and g > 75 and b >= 65 and abs(g - b) < 20:
                    door.append(x)
            if not door:
                sys.exit(f"No door in {frame}.ppm")
            edges.append((min(door), max(door)))
    print("Door edges", edges, flush=True)
    if len(set(edges)) != 3:
        sys.exit("Right did not produce three distinct views")


def check_load(folder, image, relocations, segment):
    ram = folder.read_bytes()
    base = segment * 16
    if not relocations:
        sys.exit("Missing Wolf3D fixups")
    for offset in relocations:
        word = int.from_bytes(image[offset : offset + 2], "little")
        address = base + offset
        if ram[address : address + 2] != ((word + segment) & 65535).to_bytes(2, "little"):
            sys.exit(f"{folder}: incorrect relocated word at {segment:04x}:base + {offset:x}")


here, media, work, runner = prepare("wolf", "wolf-fd.img", "g")
bart = here.parent
fat = runpy.run_path(str(bart.parent / "firmware/native/net-fat.py"))["Fat"]
floppy = fat((media / "wolf-fd.img").read_bytes())
disk = fat((media / "plain.img").read_bytes())
for name in floppy.files():
    if disk.read(name) != floppy.read(name):
        sys.exit(f"Different Wolf3D input on hard disk: {name}")
exe = work / "WOLF3D.EXE"
exe.write_bytes(floppy.read(exe.name))
image = work / "wolf.bin"
rel = work / "wolf.rel"
frinc = Path(os.environ["QEMU"]).resolve().parents[1] / "frinc/frinc"
subprocess.run([frinc, "unlz", exe, image, rel], check=True)

env = dict(os.environ, WORK=str(work), BIOS=str(media), WOLF_IMG=str(work / "plain.img"))
for key in ("PF", "G", "O"):
    env.pop(key, None)
shutil.copyfile(media / "plain.img", env["WOLF_IMG"])
subprocess.run([bart / "qgen/real.sh", runner.name, "t1", "--fpu", "off"], env=env, check=True)
capture = work / "run/t1"
check_turn(capture)
memory = capture / "mem.bin"
ram = memory.read_bytes()
(psp,) = (
    p
    for p in range(16, 0xA0000, 16)
    if ram[p - 8 : p - 2] == b"WOLF3D"
    and ram[p : p + 2] == b"\xcd\x20"
    and int.from_bytes(ram[p - 15 : p - 13], "little") == p // 16
)
if psp + 256 != 0xF990:
    sys.exit(f"Unexpected Wolf3D image base {psp + 256:x}")
fixups = [int(s, 16) * 16 + int(o, 16) for s, o in map(str.split, rel.read_text().splitlines()[2:])]
check_load(memory, image.read_bytes(), fixups, 0xF99)
python = [sys.executable, "-B"]
subprocess.run(python + [bart / "tools/seeds.py", memory, capture / "trace.txt"], env=env, check=True)
check_load(work / "g/mem2.bin", image.read_bytes(), fixups, 0xFA6)
subprocess.run([bart / "qgen/gen.sh"], env=env, check=True)
subprocess.run(python + [bart / "tools/merge.py"], env=env, check=True)
subprocess.run(python + [bart / "tools/glue.py", work / "out"], env=env, check=True)
