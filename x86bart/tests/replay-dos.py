import os
import runpy
import shlex
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[2]
media = root / "software/.bart-corpus-v1"
parent = root / "firmware/build/bart-corpus"
parent.mkdir(exist_ok=True, parents=True)
out = Path(tempfile.mkdtemp(prefix="dos-", dir=parent))
print(out, flush=True)
fat = runpy.run_path(str(root / "firmware/native/net-fat.py"))["Fat"]
volume = fat((media / "plain.img").read_bytes())
volume.add("MARK.COM", (media / "MARK.COM").read_bytes())
inputs = (b"BETA\r\nALPHA\r\n", b"ALPHA\r\n")
for i, data in enumerate(inputs):
    volume.add(f"IN{i}.TXT", data)
payload = bytes(i % 251 for i in range(65537))
volume.add("DATA.BIN", payload)
batch = ["@echo off", "md SRC", "md DST", "copy DATA.BIN SRC\\DATA.BIN > NUL"]
cases = [("M2", "MARK 2"), ("M17", "MARK 17")]
for prog in ["MORE", "FIND", "SORT"]:
    args = ' "BETA"' if prog == "FIND" else ""
    for i in range(2):
        label = f"{prog}{i}"
        cases.append((label, f"{prog}{args} < IN{i}.TXT > {label}.OUT"))
cases.append(("COPY", "XCOPY SRC\\DATA.BIN DST\\"))
for label, cmd in cases:
    batch += [
        cmd,
        f"if errorlevel 2 goto bad{label}",
        f"if errorlevel 1 goto one{label}",
        f"echo {label}=0>> SEEN.TXT",
        f"goto end{label}",
        f":one{label}",
        f"echo {label}=1>> SEEN.TXT",
        f"goto end{label}",
        f":bad{label}",
        f"echo {label}=other>> SEEN.TXT",
        f":end{label}",
    ]
batch += ["smartdrv /c", "echo CORPUS-DONE"]
volume.add("CORPUS.BAT", ("\r\n".join(batch) + "\r\n").encode())
disk = out / "dos.img"
disk.write_bytes(volume.data)
cmd = [
    str(root / "firmware/build/native/esp386dx-native"),
    "--bios",
    str(media / "bios.bin"),
    "--vga-bios",
    str(media / "vgabios.bin"),
    "--disk",
    str(disk),
    "--boot",
    "disk",
    "--keyboard",
    "de",
    "--fpu",
    "off",
    "--after-line",
    "C:\\>",
    "--type",
    "corpus\r",
    "--expect-line",
    "CORPUS-DONE",
    "--timeout",
    "180",
    "--screenshot",
    str(out / "dos.ppm"),
]
(out / "command.txt").write_text(shlex.join(cmd) + "\n")
with (out / "dos.log").open("w") as log:
    print(shlex.join(cmd), flush=True)
    subprocess.run(
        cmd,
        stdout=log,
        stderr=subprocess.STDOUT,
        cwd=out,
        check=True,
        timeout=180,
        env={**os.environ, "LC_ALL": "C"},
    )
result = fat(disk.read_bytes())
statuses = result.read("SEEN.TXT").decode("ascii").splitlines()
expected = [k + ("=1" if k == "FIND1" else "=0") for k, _ in cases]
if statuses != expected:
    raise ValueError(f"Unexpected DOS errorlevels: {statuses}")
for prog, outputs in {
    "MORE": [b"\r\n" + data for data in inputs],
    "FIND": [b"BETA\r\n", b""],
    "SORT": [b"ALPHA\r\nBETA\r\n", inputs[1]],
}.items():
    for i, wanted in enumerate(outputs):
        actual = result.read(f"{prog}{i}.OUT")
        if actual != wanted:
            raise ValueError(f"{prog}{i}: {actual!r}")
        print(prog, i, repr(actual))
if result.read("DST/DATA.BIN") != payload:
    raise ValueError("XCOPY destination differs")
print("DOS errorlevels", statuses, "XCOPY matched all", len(payload), "bytes")
