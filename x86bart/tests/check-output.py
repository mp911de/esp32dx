import os
import subprocess
import sys
import tempfile
from pathlib import Path

build = Path(sys.argv[1]).resolve()
SHIM = """#!/bin/sh
case " $* " in *" direct.S "*) echo >> "$COUNT";; esac
[ "$(wc -l < "$COUNT")" -lt "$FAIL_AT" ] || exit 1
PATH=${PATH#*:} exec riscv32-esp-elf-gcc "$@"
"""
PROGRAM = bytes.fromhex("31c0 b90a00 01c8 050100 890600 02 e2f5 a10002 8b1e0402 01d8 a30602 b44c cd21")

with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    shim = work / "bin/riscv32-esp-elf-gcc"
    shim.parent.mkdir()
    shim.write_text(SHIM)
    shim.chmod(0o755)
    count, output = work / "count", work / "p.bart"
    (work / "p.com").write_bytes(PROGRAM)
    subprocess.run([build / "frinc/cle/clets", "-o", work / "p.cle", work / "p.com"], check=True)
    subprocess.run([build / "_deps/qemu-src/build/qgen", "-o", work / "p.ir", work / "p.cle"], check=True)

    def frinc(fail_at):
        count.write_text("")
        env = {**os.environ, "PATH": f"{shim.parent}:{os.environ['PATH']}", "COUNT": str(count), "FAIL_AT": str(fail_at)}
        command = [build / "frinc/frinc", "--backend=direct", "--most=10000", "-w", work, "-o", output, work / "p.cle", work / "p.ir"]
        status = subprocess.run(command, env=env, capture_output=True, check=False).returncode
        return status, len(count.read_text().splitlines())

    assert frinc(2) == (1, 2), "the second assembly did not fail"
    assert not output.exists(), f"a failed run left {output.stat().st_size} bytes"
    status, passes = frinc(1000)
    assert not status and passes > 1 and output.stat().st_size, "a good run wrote no output"
    before = output.read_bytes()
    assert frinc(2)[0] == 1 and output.read_bytes() == before, "a failed run changed the output of the run before"
    assert not list(work.glob("*.tmp")), "a temporary file stayed"
    print(f"frinc output: ok, {passes} passes")
