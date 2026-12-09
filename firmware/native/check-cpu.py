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


def observe(build, executable, variant, case):
    stem = f"test386-{case['id']}"
    rom = build / f"{stem}.bin"
    text = build / f"{variant}-{case['id']}-text.txt"
    result = subprocess.run([str(executable), str(rom), str(text)], stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=60, check=False)
    output = result.stdout.decode("utf-8", errors="replace")
    (build / f"{variant}-{case['id']}-post.log").write_text(output)
    posts = re.findall(r"^POST (0x[0-9A-F]{2})$", output, re.MULTILINE)
    terminal = re.findall(r"^(?:FINAL .*|abort: .*|IP .*|@ .*|gate type = .*)$", output, re.MULTILINE)
    observation = {"rom_sha256": digest(rom), "posts": posts, "exit": result.returncode,
                   "terminal": terminal, "output_sha256": hashlib.sha256(result.stdout).hexdigest(),
                   "text_sha256": digest(text), "text_rows": len(text.read_text().splitlines())}
    if case["outcome"] == "completed_with_skips":
        reference = build / "source" / "test386" / "test386-EE-reference.txt"
        comparison = compare_reference(reference, text)
        (build / f"{variant}-reference-comparison.json").write_text(json.dumps(comparison, indent=2) + "\n")
        observation["arithmetic"] = comparison
    return observation


def main():
    native = Path(__file__).resolve().parent
    build = native.parent / "build" / "native"
    expectations = json.loads((native / "cpu-expectations.json").read_text())
    pins = {name: sha for sha, name in
            (line.split() for line in (native / "cpu.sha256").read_text().splitlines())}
    reference = "source/test386/test386-EE-reference.txt"
    if digest(build / "cpu" / reference) != pins[reference]:
        raise ValueError("Arithmetic reference changed")
    excluded_posts = ({skip["post"] for skip in expectations["skips"]} |
                      {disabled["post"] for disabled in expectations["disabled_tests"]})
    for variant, executable in (("interpreter", "test386-native"), ("fast", "test386-native-fast")):
        passing_posts = []
        for case in expectations["cases"]:
            observed = observe(build / "cpu", build / executable, variant, case)
            expected = dict(case["expected"][variant])
            expected.update({
                "rom_sha256": pins[f"test386-{case['id']}.bin"],
                "output_sha256": pins[f"{variant}-{case['id']}-post.log"],
                "text_sha256": pins[f"{variant}-{case['id']}-text.txt"],
            })
            if observed != expected:
                print(json.dumps(observed, indent=2))
                raise ValueError(f"CPU result changed: {variant}, {case['id']}")
            print(f"{case['outcome']} {variant} 128 KiB ROM, POST {observed['posts'][-1]}: {case['test']}")
            if "arithmetic" in observed:
                passing_posts.extend(post for post in observed["posts"][:-1] if post not in excluded_posts)
                comparison = observed["arithmetic"]
                print(f"REFERENCE {variant}: {comparison['actual_rows']} rows, "
                      f"{len(comparison['groups'])} instruction groups, "
                      f"{sum(comparison['differences'].values())} differences")
        print(f"PASS {variant}: " + ", ".join(dict.fromkeys(passing_posts)))
    for skip in expectations["skips"]:
        print(f"FAIL AND SKIPPED {skip['name']}: {skip['reason']}")
    for disabled in expectations["disabled_tests"]:
        print(f"SKIPPED {disabled['post']} {disabled['name']}: {disabled['reason']}")
    print("check-cpu passed, pinned to known-failing suite states, suite has NOT passed")


if __name__ == "__main__":
    main()
