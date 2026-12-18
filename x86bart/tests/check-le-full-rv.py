import argparse
import os
import re
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

here = Path(__file__).resolve().parent


def check(tool, module, library, rounds):
    return subprocess.run([tool, module, library, str(rounds)], check=False, capture_output=True, text=True)


def main():
    cli = argparse.ArgumentParser(description="Compare every signed RV32 driver module with its Mac build")
    cli.add_argument("modules", type=Path)
    cli.add_argument("--rounds", type=int, default=64)
    args = cli.parse_args()
    modules = sorted(args.modules.glob("l*.bin"))
    if not modules:
        raise SystemExit("no driver modules")
    with tempfile.TemporaryDirectory() as temp:
        tool = Path(temp) / "rv"
        subprocess.run(["cc", "-O2", "-Wall", "-Wextra", f"-I{here.parent / 'modules'}", here / "le-full-rv.c", "-o", tool], check=True)
        library = {m: m.with_name(m.name + ".dylib") for m in modules}
        broken = Path(temp) / "broken.bin"
        data = bytearray(modules[0].read_bytes())
        entry = int.from_bytes(data[104:108], "little") - 0x4A000000 + 80
        data[entry : entry + 4] = bytes.fromhex("13000000")
        broken.write_bytes(data)
        if check(tool, broken, library[modules[0]], 4).returncode != 1:
            raise SystemExit("a damaged module was not detected")
        with ThreadPoolExecutor(max(1, (os.cpu_count() or 2) - 2)) as pool:
            results = list(pool.map(lambda m: check(tool, m, library[m], args.rounds), modules))
    failed = [(m.name, r.stdout + r.stderr) for m, r in zip(modules, results, strict=True) if r.returncode]
    total = [sum(v) for v in zip(*(map(int, re.findall(r"=(\d+)", r.stdout)) for r in results if not r.returncode), strict=True)]
    for name, text in failed[:5]:
        print(name, text.strip())
    if total:
        print("modules={} sites={} trials={} completed={} guest-bytes={}".format(len(modules) - len(failed), *total))
    if failed:
        raise SystemExit(f"{len(failed)} modules differ")


if __name__ == "__main__":
    main()
