import os
import runpy
import shlex
import subprocess
import tempfile
import time
from pathlib import Path

root = Path(__file__).resolve().parents[2]
media = root / "software/.bart-corpus-v1"
parent = root / "firmware/build/bart-corpus"
parent.mkdir(exist_ok=True, parents=True)
out = Path(tempfile.mkdtemp(prefix="mark-", dir=parent))
print(out, flush=True)
volume = runpy.run_path(str(root / "firmware/native/net-fat.py"))["Fat"](
    (media / "plain.img").read_bytes()
)
entry = next(
    i
    for i in range(volume.root, volume.start, 32)
    if volume.data[i : i + 11] == b"AUTOEXECBAT"
)
volume.data[entry : entry + 11] = b"STARTUP BAT"
volume.add("MARK.COM", (media / "MARK.COM").read_bytes())
volume.add(
    "AUTOEXEC.BAT",
    b"@echo off\r\ncall STARTUP.BAT\r\nMARK 2\r\nMARK 17\r\necho RETURNED > COM1\r\n",
)
disk = out / "marks.img"
disk.write_bytes(volume.data)
qemu = Path(os.environ["QEMU"])
ports, serial = out / "port.bin", out / "serial.txt"
cmd = [
    str(qemu / "build/qemu-system-i386"),
    "-L",
    str(qemu / "pc-bios"),
    "-machine",
    "pc,accel=tcg",
    "-cpu",
    "486",
    "-m",
    "16",
    "-display",
    "none",
    "-nic",
    "none",
    "-monitor",
    "none",
    "-serial",
    f"file:{serial}",
    "-chardev",
    f"file,id=marks,path={ports}",
    "-device",
    "isa-debugcon,iobase=0x8910,chardev=marks",
    "-drive",
    f"format=raw,file={disk}",
]
(out / "command.txt").write_text(shlex.join(cmd) + "\n")
with (
    (out / "qemu.log").open("w") as log,
    subprocess.Popen(cmd, stdout=log, stderr=log) as process,
):
    try:
        until = time.monotonic() + 60
        while not (serial.exists() and b"RETURNED" in serial.read_bytes()):
            if process.poll() is not None or time.monotonic() > until:
                raise RuntimeError(f"No DOS return marker, see {log.name}")
            time.sleep(0.05)
    finally:
        if process.poll() is None:
            process.terminate()
    process.wait(timeout=10)
actual = ports.read_bytes()
if actual != bytes([2, 17]):
    raise SystemExit(f"Unexpected port bytes: {actual.hex()}")
print("Port 8910h wrote", actual.hex(" "), "and DOS reached RETURNED")
