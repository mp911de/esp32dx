#!/usr/bin/env python3
from pathlib import Path
import json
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
    expectations = json.loads((Path(__file__).with_name("cpu-expectations.json")).read_text())
    rewritten = 0
    originals = {}
    for path in (root / "src").rglob("*.asm"):
        text = path.read_text()
        text, count = re.subn(
            r"^([ \t]*[a-z][a-z0-9]*[ \t]+)(\[[^\]\n]+\])([ \t]*,[ \t]*)(byte|word|dword)[ \t]+",
            r"\1\4 \2\3", text, flags=re.MULTILINE,
        )
        rewritten += count
        originals[path.relative_to(root).as_posix()] = text
    print(f"ok   nasm     moved {rewritten} operand-size qualifiers for NASM 3 compatibility")
    skips = {skip["id"]: skip for skip in expectations["skips"]}
    for case in expectations["cases"]:
        files = dict(originals)
        for skip_id in case["skip_ids"]:
            skip = skips[skip_id]
            text = files[skip["file"]]
            if text.count(skip["start"]) != 1:
                raise ValueError(f"Skip start changed: {skip_id}")
            start = text.index(skip["start"])
            end = text.index(skip["end"], start)
            if skip.get("after_end"):
                end += len(skip["end"])
            files[skip["file"]] = (
                text[:start] + f"\tjmp {skip['label']}\n" + text[start:end] +
                f"{skip['label']}:\n" + text[end:]
            )
        text = files["src/configuration.asm"]
        for key, value in {"OUT_PORT": "0xe9", "ROM128": "1"}.items():
            text, count = re.subn(rf"^{key} equ .*", f"{key} equ {value}", text, flags=re.MULTILINE)
            if count != 1:
                raise ValueError(f"Missing configuration: {key}")
        files["src/configuration.asm"] = text
        for name, content in files.items():
            (root / name).write_text(content)
        stem = f"test386-{case['id']}"
        subprocess.run(
            [nasm, "-i", str(root / "src") + "/", "-f", "bin",
             str(root / "src" / "test386.asm"), "-l", str(build / f"{stem}.lst"),
             "-o", str(build / f"{stem}.bin")], check=True,
        )
        if (build / f"{stem}.bin").stat().st_size != 128 * 1024:
            raise ValueError(f"{stem}.bin is not a 128 KiB ROM")


if __name__ == "__main__":
    main()
