#!/usr/bin/env python3

import hashlib
import importlib.util
import sys
from pathlib import Path

GAP = 4

TOOLS = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("gate_proof", TOOLS / "gate-proof.py")
proof = importlib.util.module_from_spec(spec)
spec.loader.exec_module(proof)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def pair(old, new):
    width = max(len(old[0]), len(new[0]))
    height = max(len(old), len(new))
    rows = []
    for y in range(height):
        left = (old[y] if y < len(old) else b"").ljust(width, b"\x40")
        right = (new[y] if y < len(new) else b"").ljust(width, b"\x40")
        rows.append(left + b"\x40" * 3 * GAP + right)
    return rows


def main():
    if len(sys.argv) != 4:
        sys.exit("Usage: repin.py PINS.sha256 OLD_FOLDER NEW_FOLDER")
    pins, old_folder, new_folder = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    lines, changed, rows = [], [], []
    for line in pins.read_text().splitlines():
        pinned, name = line.split()
        old, new = old_folder / name, new_folder / name
        if not old.is_file() or digest(old) != pinned:
            sys.exit(f"{old} is not the pinned {name}: run the Gate on the old tree first")
        now = digest(new)
        if now != pinned:
            changed.append(name)
            if new.suffix == ".ppm":
                rows.extend(pair(proof.frame(old), proof.frame(new)))
                rows.extend([b""] * GAP)
        lines.append(f"{now}  {name}")
    if not changed:
        print(f"{pins.name}: nothing moved")
        return 0
    if rows:
        width = max(len(row) for row in rows)
        sheet = TOOLS.parent / "build" / "proof" / f"repin-{pins.stem}.png"
        sheet.parent.mkdir(parents=True, exist_ok=True)
        sheet.write_bytes(proof.png(width // 3, [row.ljust(width, b"\x40") for row in rows[:-GAP]]))
        print(f"Proof: {sheet} (old left, new right)")
    for name in changed:
        print(f"moved  {name}")
    pins.write_text("\n".join(lines) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
