#!/usr/bin/env python3
from pathlib import Path
import re
import shutil
import subprocess
import sys


def main():
    archive, build, nasm = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3]
    source = build / "source"
    if source.exists():
        shutil.rmtree(source)
    for path in archive.rglob("*"):
        if path.is_file() and (path.suffix == ".asm" or
                               path.name in ("COPYING", "AUTHORS", "test386-EE-reference.txt")):
            target = source / "test386" / path.relative_to(archive)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, target)
    root = source / "test386"
    rewritten = 0
    for path in (root / "src").rglob("*.asm"):
        text = path.read_text()
        text, count = re.subn(
            r"^([ \t]*[a-z][a-z0-9]*[ \t]+)(\[[^\]\n]+\])([ \t]*,[ \t]*)(byte|word|dword)[ \t]+",
            r"\1\4 \2\3", text, flags=re.MULTILINE,
        )
        rewritten += count
        path.write_text(text)
    print(f"ok   nasm     moved {rewritten} operand-size qualifiers for NASM 3 compatibility")
    config = root / "src/configuration.asm"
    text = config.read_text()
    for key, value in {"OUT_PORT": "0xe9", "ROM128": "1"}.items():
        text, count = re.subn(rf"^{key} equ .*", f"{key} equ {value}", text, flags=re.MULTILINE)
        if count != 1:
            raise ValueError(f"Missing configuration: {key}")
    config.write_text(text)
    stem = "test386-continuation"
    subprocess.run(
        [nasm, "-i", str(root / "src") + "/", "-f", "bin",
         str(root / "src" / "test386.asm"), "-l", str(build / f"{stem}.lst"),
         "-o", str(build / f"{stem}.bin")], check=True,
    )
    if (build / f"{stem}.bin").stat().st_size != 128 * 1024:
        raise ValueError(f"{stem}.bin is not a 128 KiB ROM")


if __name__ == "__main__":
    main()
