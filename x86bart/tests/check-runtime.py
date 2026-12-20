import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
CASES = (
    ("shared", True, "partial overlap veto, adjacent write and second LES read fault"),
    ("boundary", True, "a word or dword access across the end of RAM leaves the RAM path"),
    ("fault", True, "a fault with equal state is accepted"),
    ("fault-selector", False, "a fault with a wrong segment selector is caught"),
    ("fault-base", False, "a fault with a wrong segment base is caught"),
    ("saved", True, "a saved flags word may differ in an undefined bit"),
    ("rewrite", True, "a saved flags word written again with the same value is accepted when equal"),
    ("rewrite-wrong", False, "a saved flags word written again is exact"),
)


def main():
    parser = argparse.ArgumentParser(description="Check the RAM bounds and the exact verifier against a stub CPU")
    parser.add_argument("--runtime", type=Path, default=HERE.parent / "runtime")
    args = parser.parse_args()
    failures = 0
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        (work / "aot_cfg.h").write_text("#define AOT_FUNCS 1\n#define AOT_SHARED_MEMORY 1\n#define AOT_VERIFY_EXACT\n")
        program = work / "check"
        subprocess.run(["cc", "-O1", "-std=gnu17", "-w", "-DI386_OPT1", "-I", work, "-I", args.runtime.resolve(),
                        HERE / "check-runtime.c", args.runtime.resolve() / "aot_rt.c", "-o", program], check=True)
        for name, passes, claim in CASES:
            done = subprocess.run([program, name], capture_output=True, text=True, timeout=30, check=False)
            right = done.returncode == (0 if passes else 1) and (passes or "BAD " in done.stderr)
            failures += not right
            print(f"{'ok  ' if right else 'FAIL'} {name:15} exit {done.returncode}: {claim}")
    print(f"{len(CASES)} cases, {failures} failures")
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main())
