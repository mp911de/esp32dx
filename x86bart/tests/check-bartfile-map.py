import subprocess
import sys
from pathlib import Path

bart = Path(__file__).resolve().parents[1]
work = Path(sys.argv[1]).resolve() / "bartfile-map"
work.mkdir(parents=True, exist_ok=True)
sources = [Path(__file__).with_suffix(".c").resolve(), bart / "frinc/bartfile-dos.c", bart / "cle/cle-file.c", bart / "cle/file.c"]
subprocess.run(["clang", "-O2", "-Wall", "-Werror", "-I", bart / "frinc", "-I", bart / "cle", "-I", bart / "modules", *sources, "-o", work / "check"], check=True)
status = 0
for path in sys.argv[2:]:
    print(path, flush=True)
    status |= subprocess.run([work / "check", path, work / "header"], check=False).returncode
sys.exit(status)
