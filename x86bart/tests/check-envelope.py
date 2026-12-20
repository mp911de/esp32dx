import argparse
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
BART = HERE.parent


def main():
    parser = argparse.ArgumentParser(description="Check that a module loads and a damaged or foreign one does not")
    parser.add_argument("--header", type=Path, default=BART / "modules")
    args = parser.parse_args()
    seal = runpy.run_path(str(BART / "tools/seal.py"))
    payload = bytes(range(256)) * 300
    good = seal["seal"](payload, 0)

    def flipped(at):
        return good[:at] + bytes([good[at] ^ 1]) + good[at + 1:]

    cases = (
        ("good", good, True),
        ("payload-bit", flipped(len(good) - 7), False),
        ("checksum-bit", flipped(16), False),
        ("header-zero-bit", flipped(60), False),
        ("other-firmware", seal["seal"](payload, 0, "0.0.0"), False),
        ("old-abi", good[:4] + b"\x01\x00" + good[6:], False),
        ("short", good[:-1], False),
        ("long", good + b"\0", False),
    )
    failures = 0
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        program = work / "check"
        subprocess.run(["cc", "-O1", "-std=gnu17", "-Wall", "-Werror", "-Wno-unused-function", "-I", args.header.resolve(),
                        f'-DBART_FIRMWARE="{seal["FIRMWARE"]}"', HERE / "check-envelope.c", "-o", program], check=True)
        for name, module, loads in cases:
            path = work / (name + ".bin")
            path.write_bytes(module)
            loaded = subprocess.run([program, path, "0"], timeout=30, check=False).returncode == 0
            try:
                seal["check"](module, 0)
                checked = True
            except ValueError:
                checked = False
            right = loaded == loads and checked == loads
            failures += not right
            print(f"{'ok  ' if right else 'FAIL'} {name:16} C {'loads' if loaded else 'refuses'}, "
                  f"Python {'accepts' if checked else 'refuses'}")
    print(f"{len(cases)} cases, {failures} failures")
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main())
