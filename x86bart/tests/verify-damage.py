import os
import subprocess
import sys
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

build = Path(sys.argv[1]).resolve()
tool = build / "frinc/cle/cle-damage"
files = sorted((build / "check/cle").glob("*.cle"))
seeds = subprocess.check_output([tool, "--seeds", *files], text=True, timeout=30).splitlines()


def damage(job):
    path, seed = job
    result = subprocess.run([tool, "--seed", seed, path], capture_output=True, text=True, timeout=60)
    if result.returncode:
        raise SystemExit(f"{path}, seed {seed}: {result.stdout}{result.stderr}")
    counts = {}
    for line in result.stdout.splitlines():
        if " accepted " in line:
            label, count = line.split(" accepted 0 of ")
            counts[label.strip()] = int(count)
    if len(counts) != 8:
        raise SystemExit(f"{path}: incomplete damage results")
    return counts


totals = Counter()
with ThreadPoolExecutor(os.cpu_count()) as pool:
    for row in pool.map(damage, sorted(zip(files, seeds, strict=True), key=lambda x: -x[0].stat().st_size)):
        totals.update(row)
for name, trials in totals.items():
    print(f"{name:26} accepted 0 of {trials}")
print(f"{len(files)} files")
