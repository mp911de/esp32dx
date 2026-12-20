import argparse
import os
import re
import runpy
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
BART = HERE.parent
FAT = runpy.run_path(str(BART.parent / "firmware/native/net-fat.py"))["Fat"]
UNCHANGED = ["89ABCDEF 1"] * 6
EXPECTED = [*UNCHANGED, "89AB0003 0"]
SOURCE_ZERO = re.compile(r"^.*= cc_dst \? \(u32\)__builtin_c[tl]z\(cc_dst\).*\n.*\n", re.MULTILINE)


def guest(args, name, host, module):
    directory = args.output / name
    modules = directory / "modules"
    modules.mkdir(parents=True)
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
    if module:
        subprocess.run([sys.executable, BART / "modules/host.py", module, module / "module/module.bin",
                        modules / "bm.bin"], env=env, check=True)
        shutil.copyfile(args.output / "bm.bin", modules / "bm.bin")
    image = FAT(args.disk.read_bytes())
    image.add("BSF.COM", (args.output / "BSF.COM").read_bytes())
    image.add("TRIAL.BAT", b"@ECHO OFF\r\nBSF > OUT.TXT\r\nECHO ALL-RETURNED\r\n")
    disk = directory / "disk.img"
    disk.write_bytes(image.data)
    with (directory / "log").open("w") as log:
        subprocess.run([host, "--bios", args.native / "bios.bin", "--vga-bios", args.native / "vgabios.bin",
                        "--disk", disk, "--boot", "disk", "--keyboard", "de", "--after-line", "C:\\>",
                        "--type", "TRIAL\r", "--expect-line", "ALL-RETURNED", "--timeout", "90", "--screenshot", "end.ppm"],
                       cwd=directory, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=120, check=False)
    lines = FAT(disk.read_bytes()).read("OUT.TXT").decode().split("\r\n")[:-1]
    text = (directory / "log").read_text(errors="replace")
    counts = re.findall(r"^VERIFY .*? good (\d+) bad (\d+) ", text, re.MULTILINE)
    return lines, sum(int(g) for g, _ in counts), sum(int(b) for _, b in counts)


def check(args):
    args.output.mkdir()
    com = args.output / "BSF.COM"
    subprocess.run(["nasm", "-f", "bin", HERE / "bsf.asm", "-o", com], check=True)
    work = args.output / "work"
    subprocess.run([sys.executable, BART / "tools/translate-mov.py", com, args.output / "bm.bin", "--full-blocks",
                    "--qgen", args.qgen, "--bios", args.bios, "--flags", args.flags,
                    "--work", work], check=True, stdout=subprocess.DEVNULL, timeout=200)
    planted = args.output / "planted"
    shutil.copytree(work, planted)
    cold = planted / "aot_cold0.c"
    text, sites = SOURCE_ZERO.subn(lambda m: m[0] + "    cc_dst = !cc_dst;\n", cold.read_text())
    cold.write_text(text)
    native = args.native / "esp386dx-native"
    failures = 0

    def claim(ok, name, detail):
        nonlocal failures
        failures += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {name}: {detail}")

    claim(sites >= len(UNCHANGED), "plant", f"{sites} BSF and BSR sites in the generated C")
    lines, _, _ = guest(args, "interpreter", native, None)
    claim(lines == EXPECTED, "interpreter", ", ".join(lines))
    lines, _, _ = guest(args, "translated", args.host, work)
    claim(lines == EXPECTED, "translated", ", ".join(lines))
    lines, _, _ = guest(args, "translated-planted", args.host, planted)
    claim(lines != EXPECTED and [x[:8] for x in lines] == [x[:8] for x in EXPECTED],
          "translated with wrong ZF shows it", ", ".join(lines))
    _, good, bad = guest(args, "verify", args.verify_host, work)
    claim(good > 0 and bad == 0, "exact verifier", f"good {good} bad {bad}")
    _, good, bad = guest(args, "verify-planted", args.verify_host, planted)
    claim(bad > 0, "exact verifier catches wrong ZF", f"good {good} bad {bad}")
    print(f"{failures} failures")
    return bool(failures)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description="BSF and BSR with source 0 keep the destination")
    for option in ("native", "host", "verify-host", "disk", "qgen", "bios", "flags", "output"):
        cli.add_argument("--" + option, required=True, type=lambda s: Path(s).resolve())
    sys.exit(check(cli.parse_args()))
