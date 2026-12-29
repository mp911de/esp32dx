import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
CASES = (
    ("shared", True, "a refused store, a store below and one above the code, and a refused second LES read"),
    ("boundary", True, "a word or dword access across the end of RAM leaves the RAM path"),
    ("fault", True, "a fault left to the interpreter with equal state is accepted"),
    ("fault-selector", False, "a fault with a wrong segment selector is caught"),
    ("fault-base", False, "a fault with a wrong segment base is caught"),
    ("saved", True, "a saved flags word may differ in an undefined bit"),
    ("int16", True, "the flags INT saves through a 16-bit gate may differ in an undefined bit"),
    ("int32", True, "the flags INT saves through a 32-bit gate may differ in an undefined bit"),
    ("int32-wrong", False, "the flags INT saves in protected mode are exact in a defined bit"),
    ("rewrite", True, "a saved flags word written again with the same value is accepted when equal"),
    ("rewrite-wrong", False, "a saved flags word written again is exact"),
    ("sti", True, "a call that ends behind STI takes the clock of STI"),
    ("string-out", True, "an interrupt breaks REP OUTSB off and the reference breaks off at the same byte"),
    ("string-in", True, "an interrupt breaks REP INSB off and the reference breaks off at the same byte"),
    ("string-out-last", True, "an interrupt on the last byte of REP OUTSB ends the call"),
    ("string-in-last", True, "an interrupt on the last byte of REP INSB ends the call"),
    ("string-out-wrong", False, "REP OUTSB broken off without an interrupt is caught"),
    ("string-in-wrong", False, "REP INSB broken off without an interrupt is caught"),
)


def main():
    parser = argparse.ArgumentParser(description="Check the RAM bounds and the exact verifier against a stub CPU")
    parser.add_argument("--runtime", type=Path, default=HERE.parent / "runtime")
    args = parser.parse_args()
    failures = 0
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        (work / "aot_cfg.h").write_text("#define AOT_FUNCS 1\n#define AOT_VERIFY_EXACT\n")
        program = work / "check"
        subprocess.run(["cc", "-O1", "-std=gnu17", "-w", "-DI386_OPT1", "-I", work, "-I", args.runtime.resolve(),
                        HERE / "check-runtime.c", args.runtime.resolve() / "aot_rt.c", "-o", program], check=True)
        for name, passes, claim in CASES:
            done = subprocess.run([program, name], capture_output=True, text=True, timeout=30, check=False)
            right = done.returncode == (0 if passes else 1) and (passes or "BAD " in done.stderr or "extra reference I/O" in done.stderr)
            failures += not right
            print(f"{'ok  ' if right else 'FAIL'} {name:15} exit {done.returncode}: {claim}")
    print(f"{len(CASES)} cases, {failures} failures")
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main())
