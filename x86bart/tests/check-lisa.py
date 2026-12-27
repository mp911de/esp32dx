#!/usr/bin/env python3
import collections
import csv
import re
import sys
from pathlib import Path

LISA = Path(__file__).resolve().parent.parent / "lisa"
KINDS = ("change", "report", "condition", "none")
FIELDS = ["id", "kind", "name", "source", "text"]
PASS_INFO = re.compile(r'^const PassInfo pass_(\w+) = \{\s*"([^"]*)",\s*"([^"]*)",\s*PASS_(CHANGE|REPORT),\s*run\s*\};$', re.MULTILINE)
PASS_MACRO = re.compile(r'^PASS_(CHANGE|COUNT)_(?:OPS|BLOCKS|DEAD_WRITES)\(\s*(\w+),\s*"([^"]*)",\s*"([^"]*)",[^;]*\);$', re.MULTILINE)
FIXTURE = re.compile(r"(.+)\.(in|out|miss|segments)\.ir")
TIER = re.compile(r"TIER\((\w+), (\w+(?:, \w+)*)\)")
Item = collections.namedtuple("Item", "id kind name")


def fixture(name, kind):
    return LISA / "fixtures" / f"{name}.{kind}.ir"


def read_items(problems):
    functions = set(re.findall(r"(\w+)\(", (LISA / "pass.h").read_text()))
    items = []
    for path in sorted((LISA / "items").glob("*.csv")):
        numbers = []
        with path.open(newline="") as file:
            rows = csv.DictReader(file)
            if rows.fieldnames != FIELDS:
                problems.append(f"{path.name} needs the header {','.join(FIELDS)}")
                continue
            for row in rows:
                where = f"{path.name}:{rows.line_num}"
                if None in row or not all(row[f] and row[f] == row[f].strip() for f in FIELDS):
                    problems.append(f"{where} needs five fields")
                    continue
                item = Item(row["id"], row["kind"], row["name"])
                number = re.fullmatch(re.escape(path.stem.upper()) + r"-(\d{2,})", item.id)
                if number:
                    numbers.append(int(number[1]))
                else:
                    problems.append(f"{where} bad id {item.id}")
                if item.kind not in KINDS:
                    problems.append(f"{where} unknown kind {item.kind}")
                    continue
                if item.kind in ("change", "report"):
                    good = re.fullmatch(re.escape(path.stem) + r"(-[a-z0-9]+)+", item.name)
                elif item.kind == "condition":
                    good = item.name == "-" or set(re.split(r", ?", item.name)) <= functions
                else:
                    good = item.name == "-"
                if good:
                    items.append(item)
                else:
                    problems.append(f"{where} bad name {item.name} for {item.kind}")
        for number, count in collections.Counter(numbers).items():
            if count > 1:
                problems.append(f"{path.name} repeats number {number:02d}")
        for number in sorted(set(range(1, max(numbers, default=0) + 1)) - set(numbers)):
            problems.append(f"{path.name} has no number {number:02d}")
    return items


def check_pass_info(path, item):
    text = path.read_text()
    found = PASS_INFO.findall(text) + [
        (symbol, name, item_id, "CHANGE" if kind == "CHANGE" else "REPORT")
        for kind, symbol, name, item_id in PASS_MACRO.findall(text)
    ]
    if len(found) != 1:
        return [f"passes/{path.name} needs one PassInfo line, found {len(found)}"]
    symbol, name, item_id, kind = found[0]
    problems = []
    if symbol != path.stem.replace("-", "_") or name != path.stem:
        problems.append(f"passes/{path.name} names its PassInfo pass_{symbol} {name}")
    if item and (item_id, kind.lower()) != (item.id, item.kind):
        problems.append(f"passes/{path.name} declares {item_id} {kind.lower()}, the CSV line says {item.id} {item.kind}")
    return problems


def check_tiers(kinds):
    problems = []
    tiers = {}
    member = collections.defaultdict(list)
    for line in (LISA / "tiers.def").read_text().splitlines():
        match = TIER.fullmatch(line)
        if not match:
            problems.append(f"tiers.def bad line {line}")
            continue
        name, steps = match[1], match[2].split(", ")
        for step in steps:
            if step.startswith("tier_") and step[5:] not in tiers:
                problems.append(f"tier {name} lists {step}, which is not an earlier Tier")
            elif step.startswith("pass_"):
                member[step[5:].replace("_", "-")].append(name)
        tiers[name] = steps
    for pass_name, kind in sorted(kinds.items()):
        found = member.get(pass_name, [])
        survey = [name for name in found if name.startswith("survey_")]
        if not found:
            problems.append(f"{pass_name} is in no Tier")
        elif kind == "report" and (len(found) > 1 or not survey):
            problems.append(f"reporting Pass {pass_name} is in {', '.join(found)}, not in one survey_ Tier")
        elif kind == "change" and (len(found) > 1 or survey):
            problems.append(f"changing Pass {pass_name} is in {', '.join(found)}, not in one changing Tier")
    return problems


def main():
    problems = []
    items = read_items(problems)
    files = {path.stem for path in (LISA / "passes").glob("*.c")}
    named = collections.Counter(item.name for item in items if item.kind in ("change", "report"))
    problems += [f"{name} belongs to {count} items" for name, count in named.items() if count > 1]
    problems += [f"passes/{name}.c has no item" for name in sorted(files - set(named))]
    by_name = {item.name: item for item in items if item.kind in ("change", "report")}
    for name in sorted(files):
        problems += check_pass_info(LISA / "passes" / f"{name}.c", by_name.get(name))
    for item in by_name.values():
        needed = [LISA / "passes" / f"{item.name}.c", fixture(item.name, "in"), fixture(item.name, "miss")]
        if item.kind == "change":
            needed.append(fixture(item.name, "out"))
        problems += [f"{item.id} has no {path.relative_to(LISA)}" for path in needed if not path.is_file()]
    for path in sorted((LISA / "fixtures").iterdir()):
        match = FIXTURE.fullmatch(path.name)
        if not match or match[1] not in by_name:
            problems.append(f"fixtures/{path.name} has no item")
    changes = {item.name for item in items if item.kind == "change"}
    problems += [f"proofs/{path.name} has no item" for path in sorted((LISA / "proofs").glob("*.c")) if path.stem not in changes | {"validate", "input"}]
    listed = [line for line in (LISA / "passes.def").read_text().splitlines() if line]
    expected = [f"PASS(pass_{name.replace('-', '_')})" for name in files]
    if sorted(listed) != sorted(expected):
        differ = sorted((collections.Counter(listed) - collections.Counter(expected)).keys()
                        | (collections.Counter(expected) - collections.Counter(listed)).keys())
        problems.append(f"passes.def does not list exactly the Pass files: {', '.join(differ)}")
    problems += check_tiers({item.name: item.kind for item in items if item.kind in ("change", "report")})
    for problem in problems:
        print(problem, file=sys.stderr)
    count = collections.Counter(item.kind for item in items)
    print(f"items {len(items)}", " ".join(f"{kind} {count[kind]}" for kind in KINDS))
    sys.exit(1 if problems else 0)


if __name__ == "__main__":
    main()
