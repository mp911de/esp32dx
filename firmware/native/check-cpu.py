#!/usr/bin/env python3
import hashlib
import json
from collections import Counter
from itertools import zip_longest
from pathlib import Path
import re
import subprocess


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def compare_reference(reference, actual):
    expected_lines = reference.read_text().splitlines()
    actual_lines = actual.read_text().splitlines()
    groups = Counter(line.split()[0] for line in expected_lines)
    differences = Counter()
    examples = {}
    for index, (expected, observed) in enumerate(zip_longest(expected_lines, actual_lines), 1):
        if expected is None or observed is None or expected.rstrip() != observed.rstrip():
            group = expected.split()[0] if expected else "extra"
            differences[group] += 1
            examples.setdefault(group, {"line": index, "expected": expected, "actual": observed})
    return {"reference_rows": len(expected_lines), "actual_rows": len(actual_lines),
            "groups": dict(sorted(groups.items())), "differences": dict(sorted(differences.items())),
            "first_differences": examples}


def main():
    native = Path(__file__).resolve().parent
    build = native.parent / "build" / "native"
    cpu = build / "cpu"
    expected = json.loads((native / "cpu-expectations.json").read_text())
    pins = {name: sha for sha, name in
            (line.split() for line in (native / "cpu.sha256").read_text().splitlines())}
    reference = cpu / "source/test386/test386-EE-reference.txt"
    rom = cpu / "test386-continuation.bin"
    for path in (reference, rom):
        if digest(path) != pins[path.relative_to(cpu).as_posix()]:
            raise ValueError(f"CPU input changed: {path}")
    for variant, suffix in (("interpreter", ""), ("fast", "-fast")):
        subprocess.run([build / f"cpu-test{suffix}"], check=True, timeout=10)
        text = cpu / f"{variant}-continuation-text.txt"
        log = cpu / f"{variant}-continuation-post.log"
        with log.open("wb") as stream:
            subprocess.run([build / f"test386-native{suffix}", rom, text], stdout=stream,
                           stderr=subprocess.STDOUT, timeout=60, check=True)
        output = log.read_text()
        posts = re.findall(r"^POST (0x[0-9A-F]{2})$", output, re.MULTILINE)
        final = output.splitlines()[-1]
        if (posts != expected["posts"] or not final.startswith("FINAL post=0xFF halted=1 ")
                or " exception=0 " not in final or final != expected["terminal"][variant]):
            raise ValueError(f"CPU did not complete as expected: {log}")
        comparison = compare_reference(reference, text)
        (cpu / f"{variant}-reference-comparison.json").write_text(json.dumps(comparison, indent=2) + "\n")
        if comparison["differences"] or text.read_bytes() != reference.read_bytes():
            raise ValueError(f"Arithmetic output differs: {text}")
        for path in (log, text):
            if digest(path) != pins[path.name]:
                raise ValueError(f"CPU result changed: {path}")
        print(f"PASS {variant}: POST {posts[-1]}, {comparison['actual_rows']} rows, "
              f"{len(comparison['groups'])} instruction groups, 0 differences")
    for disabled in expected["disabled_tests"]:
        print(f"{disabled['post']} {disabled['name']}: {disabled['reason']}")


if __name__ == "__main__":
    main()
