import hashlib
import os
import subprocess
import sys
import tempfile
from pathlib import Path


def run(command, path, *arguments, program=None):
    program = program or os.environ.get("FRINC")
    if not program:
        raise ValueError("DOS program input: set FRINC to the frinc program")
    done = subprocess.run(
        [program, command, path, *arguments], capture_output=True, text=True
    )
    if done.returncode not in (0, 1):
        done.check_returncode()
    notes = done.stderr.splitlines(keepends=True)
    message = notes.pop() if done.returncode else None
    sys.stderr.write("".join(notes))
    if message:
        raise ValueError(message.rstrip("\n").removeprefix(f"frinc: {path}: "))
    return done.stdout


def load(path, work, *, short_final_page=False, dos_primary=False):
    image, layout = work / "loaded.image", work / "loaded.layout"
    options = ["--short-final-page"] * short_final_page + ["--dos-primary"] * dos_primary
    run("load", path, image, layout, *options)
    lo, entry, *fixups = [line.split() for line in layout.read_text().splitlines()]
    return (
        bytearray(image.read_bytes()),
        int(lo[1], 16),
        (int(entry[1], 16), int(entry[2], 16)),
        [int(line[0], 16) for line in fixups],
    )


def members(data, program=None):
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "container"
        path.write_bytes(data)
        lines = run("members", path, program=program).splitlines()
    for line in lines:
        offset, size, cs, ip, relocations = map(int, line.split())
        yield {
            "offset": offset,
            "bytes": size,
            "sha256": hashlib.sha256(data[offset : offset + size]).hexdigest(),
            "cs": cs,
            "ip": ip,
            "relocations": relocations,
        }
