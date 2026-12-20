import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

build = Path(sys.argv[1]).resolve()
qemu = build / "_deps/qemu-src"
manifest = build.parent / "jobs.txt"
if not manifest.is_file():
    print(f"Missing historical emitter manifest {manifest}")
    sys.exit(2)
rows = [line.split() for line in manifest.read_text().splitlines()]
if any(len(row) != 3 for row in rows):
    raise SystemExit("Expected three fields per job: seeds memory ID")
if [row[2] for row in rows] != [f"j{i}" for i in range(1, 2131)]:
    raise SystemExit("Expected emitter jobs j1 to j2130 in order")
available = []
missing = []
seen = {}
for seeds, mem, job in rows:
    pair = Path(seeds).resolve(), Path(mem).resolve()
    if pair in seen:
        raise SystemExit(f"{job} repeats the input pair of {seen[pair]}")
    if pair[0].parent != pair[1].parent:
        raise SystemExit(f"{job} mixes seed and memory capture directories")
    seen[pair] = job
    if Path(seeds).is_file() and Path(mem).is_file():
        available.append((seeds, mem, job))
    else:
        missing.append(job)
(build / "missing.txt").write_text("".join(f"{job}\n" for job in missing))


def verify(row):
    seeds, mem, job = row
    with tempfile.TemporaryDirectory(dir=build) as temp:
        work = Path(temp)
        env = dict(os.environ, AOT_MEM=mem, AOT_LIST=seeds, AOT_OUT=temp)
        run = subprocess.run([qemu / "build/qgen", "-accel", "tcg", "-M", "isapc", "-cpu", "486",
                              "-L", qemu / "pc-bios", "-display", "none", "-S", "-nodefaults"],
                              env=env, capture_output=True, timeout=300, check=False)
        if run.returncode:
            raise SystemExit(f"{job} {seeds}: {run.stderr.decode(errors='replace')}")
        ir = work / "aot.ir"
        out = work / "tier.ir"
        subprocess.run([build / "lisa/lisa", ir, out, "--tier", "0"], check=True, timeout=30)
        if ir.read_bytes() != out.read_bytes():
            raise SystemExit(f"{job} {seeds}: tier 0 changed IR")
        emitted = work / "emitted"
        emitted.mkdir()
        subprocess.run([qemu / "build/qgen-emit", out, emitted], check=True, stdout=subprocess.DEVNULL,
                       stderr=subprocess.PIPE, timeout=30)
        files = [f"aot_gen{i}.c" for i in range(16)] + ["aot_cfg.h", "aot_tab.inc"]
        for name in files:
            if (work / name).read_bytes() != (emitted / name).read_bytes():
                raise SystemExit(f"{job} {seeds}: {name} differs")
        return sum(int(line.split()[4]) for line in ir.read_text().splitlines() if line.startswith("block "))


with ThreadPoolExecutor(os.cpu_count()) as pool:
    instructions = sum(pool.map(verify, available))
print(f"Supplied pairs only, origin unverified. Tier 0 and C parity {len(available)}/{len(rows)}, "
      f"IR instruction count {instructions}, missing {len(missing)}")
sys.exit(2 if missing else 0)
