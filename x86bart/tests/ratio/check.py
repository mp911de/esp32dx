import argparse
import fcntl
import os
import re
import subprocess
import time
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from fractions import Fraction
from itertools import repeat
from pathlib import Path

import causes
import census
import modules
from population import (
    PROGRAMS,
    copies,
    guest,
    instructions,
    measure_coverage,
    operations,
)

HERE = Path(__file__).resolve().parent
METRICS = ("RV/x86", ".text/x86-byte", "veto/entry")


def measure(folder, work):
    name = folder.name
    built = work / "modules" / name
    sites = work / (name + ".sites")
    traces = [folder / f"take{i}/trace" for i in range(5)]
    expected = 0
    for trace in traces:
        runs = re.findall(r"^TRACE calls \d+ samples (\d+)$", trace.with_name("log").read_text(errors="replace"), re.MULTILINE)
        if not runs or not all(map(int, runs)):
            raise ValueError(f"{trace}: missing capture count")
        expected += sum(map(int, runs))
    output = subprocess.check_output(
        [work / "replay", built / "mod/module.bin", *traces], text=True, env=dict(os.environ, BART_SITES=str(sites))
    )
    rv, x86, calls = map(int, output.split())
    if calls != expected or min(rv, x86) <= 0:
        raise ValueError(f"{name}: replayed {calls}/{expected} calls, {rv} RV, {x86} x86")
    ran = {int(pc, 16): int(count) for pc, count in map(str.split, sites.read_text().splitlines())}
    if sum(ran.values()) != x86:
        raise ValueError(f"{name}: {sum(ran.values())} counted runs for {x86} x86")
    text, code, data, seen = measure_coverage(folder, built, ran)
    return rv, x86, text, code, data, seen, calls, ran


def violations(rows, limits):
    for name in PROGRAMS:
        for metric, pair, limit in zip(METRICS, rows[name], limits[name], strict=True):
            if Fraction(*pair) > limit:
                yield f"{name} {metric} {pair[0]}/{pair[1]} exceeds {limit}"


def build_replayer(work):
    replay = work / "replay"
    if modules.stale(replay, [HERE / name for name in ("replay.c", "rv32.h", "rv32c.h")]):
        subprocess.run(["cc", "-O3", HERE / "replay.c", "-o", replay], check=True)


def ratios_check(inputs, work):
    print("Claim: all sampled calls replay and each pooled cost stays within its provisional limit.")
    build_replayer(work)
    with ThreadPoolExecutor(len(PROGRAMS) + 1) as pool:
        counts = pool.submit(census.run, inputs, work / "census")
        results = {name: pool.submit(measure, inputs / name, work) for name in PROGRAMS}
        rows = {}
        for name, result in results.items():
            rv, x86, text, code, data, seen, calls, _ = result.result()
            entries, vetoes = counts.result()[name]
            rows[name] = ((rv, x86), (text, code), (vetoes, entries))
            print(f"{name} RV/x86 {rv}/{x86} = {rv/x86:.5f}, .text/x86-byte {text}/{code} = {text/code:.5f}, "
                  f"veto/entry {vetoes}/{entries} = {vetoes/entries:.6%}, calls {calls}, "
                  f"observed bytes {seen}, known data excluded {data}")
    limits = {}
    for line in (HERE / "proposed.txt").read_text().splitlines():
        name, *values = line.split()
        limits[name] = list(map(Fraction, values))
    return list(violations(rows, limits))


def image_check(inputs, work):
    print("Claim: no complete loaded image or literal image anchor in the packed module.")
    errors = []
    for name in PROGRAMS:
        module = (work / "modules" / name / "mod/module.bin").read_bytes()
        _, image = guest(inputs / name)
        for match in copies(module, image):
            errors.append(f"{name} {match}")
    return errors


BASELINE = 8
TIER = 4


def measure_against_limit(folder, work):
    name = folder.name
    built = work / "modules" / name
    rv, x86, text, *_, ran = measure(folder, work)
    run, absent, module, sites = operations(folder, built / "aot.ir", ran)
    linked, length = instructions(built / "mod/module.elf")
    if length != text:
        raise ValueError(f"{name}: {length} instruction bytes in {text} bytes of .text")
    lines, errors = [], []
    for scope, value, ops, count in (("run", rv, run, x86), ("module", linked, module, sites)):
        lines.append(f"{name} {scope} RV/x86 {value}/{count} = {value/count:.5f}, baseline limit {BASELINE}, "
                     f"distance {value/count - BASELINE:+.5f}, Tier limit {TIER}, distance {value/count - TIER:+.5f}, "
                     f"QEMU operations {ops}/{count} = {ops/count:.5f}")
        if value > BASELINE * count:
            errors.append(f"{name} {scope} RV/x86 {value/count:.5f} exceeds the baseline limit {BASELINE}")
    lines[0] += f", {absent} runs at sites without IR operations"
    lines.extend(causes.report(built, sites, linked, text))
    return lines, errors


def limit_check(inputs, work):
    print(f"Claim: each module needs at most {BASELINE} RISC-V instructions per x86 instruction, run and linked.")
    build_replayer(work)
    with ProcessPoolExecutor(len(PROGRAMS)) as pool:
        results = list(pool.map(measure_against_limit, (inputs / name for name in PROGRAMS), repeat(work)))
    for lines, _ in results:
        print(*lines, sep="\n")
    return [error for _, errors in results for error in errors]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("gate", choices=GATES)
    parser.add_argument("inputs", type=Path)
    parser.add_argument("mac", type=Path)
    args = parser.parse_args()
    start = time.monotonic()
    inputs = args.inputs.resolve()
    work = inputs.with_name(inputs.name + "-gate")
    work.mkdir(exist_ok=True)
    with (work / "lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        modules.build(inputs, work / "modules", args.mac)
        errors = GATES[args.gate](inputs, work)
    for error in errors:
        print("FAIL", error)
    elapsed = time.monotonic() - start
    print(f"{args.gate} {elapsed:.2f}s")
    return int(bool(errors))


GATES = {"ratios": ratios_check, "image": image_check, "limit": limit_check}

if __name__ == "__main__":
    raise SystemExit(main())
