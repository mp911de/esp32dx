import argparse
import re
import shutil
from pathlib import Path

from wolf_irq import compile_delta


def direct(m):
    bits = m["bits"]
    cell = "mem[t31]" if bits == "8" else f"AOT_M{bits}(mem + t31)"
    if m["op"] == "ST" and m["value"] and not m["target"]:
        return m["address"] + cell + " = (" + m["value"] + ");"
    if m["op"].startswith("LD") and m["target"] and not m["value"]:
        return m["address"] + m["target"] + cell + ";"
    raise SystemExit("Unexpected memory operand")


def specialize(m):
    fn, body = m["fn"], m["body"]
    checks = []
    for i, seg in enumerate(["ss_base", "ds_base"], 2):
        if re.search(rf"\b{seg}\s*=", body):
            continue
        pattern = (
            rf"(?P<address>    (?:t31 = {seg} \+ 0x[0-9a-f]{{1,4}}u;"
            rf"|t31 = \(u16\)t31;\n    t31 = t31 \+ {seg};)\n    )"
            r"(?P<target>t\d+ = )?(?P<op>LDW?|ST)(?P<bits>8|16|32)"
            r"\(t31(?:, (?P<value>[^;\n]+))?\);"
        )
        body, count = re.subn(pattern, direct, body)
        if count:
            checks.append(
                f"s->base[{i}] < s->code_lo + s->code_n || s->base[{i}] > 0x8fffcu"
            )
    if not checks:
        return m[0]
    original = m[0].replace(
        "u32 " + fn, "static __attribute__((noinline)) u32 orig_" + fn
    )
    test = " || ".join(checks)
    return (
        original
        + f"""

u32 {fn}(AotState *s, u32 entry)
{{
    if (unlikely({test})) return orig_{fn}(s, entry);
{body}
}}"""
    )


def build(args):
    dest = args.output / "generated"
    shutil.copytree(args.irq / "generated", dest)
    names = [p.name for p in dest.glob("aot_hot*.c")] + ["aot_extra.c"]
    targets = "|".join(str(i) for i in args.functions)
    pattern = rf"u32 (?P<fn>aot_f(?:{targets}))\(AotState \*s, u32 entry\)\n\{{\n(?P<body>    LOAD16\(\);.*?STORE16\(\);)\n\}}"
    for name in names:
        path = dest / name
        path.write_text(re.sub(pattern, specialize, path.read_text(), flags=re.DOTALL))
    compile_delta(dest, args.irq / "wolf.a", args.output, args.flags, names)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("irq", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--flags", type=Path, required=True)
    parser.add_argument("--functions", type=int, nargs="+", required=True)
    build(parser.parse_args())
