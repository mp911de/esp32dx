import re
import subprocess
from collections import Counter
from enum import Enum

from population import DATA, MARKERS

CATEGORIES = [
    "work",
    "address",
    "checks",
    "slow",
    "restart",
    "exit",
    "steps",
    "frame",
    "blocks",
    "spills",
    "data",
    "runtime",
]
ACCESS = re.compile(r"\b(?:LD(?:_FOR_UPDATE)?|ST)(?:8|16|32)\(")
ADDRESS = re.compile(r"\bt31\b|_base\b")
FLOW = re.compile(r"\b(?:goto|BACK|CHAIN|INTERP|LEAVE|JUMP_OUT|STOP|eip)\b")
SOURCE = re.compile(r"(aot_(?:cold|hot|gen)\d+\.c):(\d+)")
FUNCTION = re.compile(r"^[0-9a-f]+ <([^>]+)>:")
INSN = re.compile(r"^([0-9a-f]+):\t([0-9a-f]+) +\t(\S+)\s*(.*)")
BRANCH = {
    "beq",
    "bne",
    "beqz",
    "bnez",
    "bgeu",
    "bltu",
    "blt",
    "bge",
    "bltz",
    "bgez",
    "blez",
    "bgtz",
}
Region = Enum("Region", "OUTSIDE INSTRUCTION EXCLUDED_DATA")
CallResult = Enum("CallResult", "NONE PENDING")
CodePath = Enum("CodePath", "NORMAL FAILURE")


def line_kinds(path, excluded):
    rows = [None]
    base = ip = 0
    region = Region.OUTSIDE
    for raw in path.read_text().splitlines():
        line = raw.strip()
        marker = MARKERS.search(line)
        if marker:
            if marker[1]:
                base, ip = int(marker[1], 16) * 16, int(marker[2], 16)
                pc = base + ip
            else:
                pc = base + (ip if marker[4] else int(marker[3] or marker[5], 16))
            region = Region.EXCLUDED_DATA if pc in excluded else Region.INSTRUCTION
        if raw in ("{", "}") or line.startswith(
            ("u32 aot_f", "LOAD", "WRITE_BACK_AND_RETURN", "switch", "case ", "default")
        ):
            region = Region.OUTSIDE
        if region is Region.EXCLUDED_DATA:
            kind = "data"
        elif line.startswith("WRITE_BACK_AND_RETURN"):
            kind = "writeback"
        elif line.startswith("LOAD"):
            kind = "load"
        elif line.startswith(("switch", "case ", "default")):
            kind = "dispatch"
        elif region is Region.OUTSIDE:
            kind = "frame"
        elif line.startswith(("COUNT(", "steps -=")):
            kind = "steps"
        elif line.startswith("FIP("):
            kind = "restart"
        elif ACCESS.search(line):
            kind = "access"
        elif FLOW.search(line):
            kind = "blocks"
        elif ADDRESS.search(line):
            kind = "address"
        else:
            kind = "work"
        rows.append(kind)
    return rows


def classify(rows):
    failure_starts = set()
    result = CallResult.NONE
    for i, (pc, kind, op, args) in enumerate(rows):
        if kind == "access" and op in ("beqz", "bnez") and result is CallResult.PENDING:
            if op == "beqz":
                if i + 1 < len(rows):
                    failure_starts.add(rows[i + 1][0])
            else:
                failure_starts.add(int(args.split(",")[-1].split()[0], 16))
        if op in ("jal", "jalr"):
            result = CallResult.PENDING if kind == "access" else CallResult.NONE
            if (
                result is CallResult.PENDING
                and "<ip_" in args
                and i + 1 < len(rows)
                and rows[i + 1][2] == "j"
            ):
                failure_starts.add(rows[i + 1][0])
        elif op in BRANCH or op in ("j", "ret", "jr"):
            result = CallResult.NONE
    path = CodePath.NORMAL
    for pc, kind, op, args in rows:
        if pc in failure_starts:
            path = CodePath.FAILURE
        elif kind not in ("access", "restart", "writeback"):
            path = CodePath.NORMAL
        if kind in ("data", "runtime"):
            yield kind
        elif "(sp)" in args and kind != "frame":
            yield "spills"
        elif kind in ("writeback", "restart") and op == "j":
            yield "exit"
        elif kind in ("writeback", "load", "dispatch"):
            yield "frame"
        elif path is CodePath.FAILURE:
            yield "exit" if op == "j" or op in BRANCH else "restart"
        elif kind != "access":
            yield kind
        elif op in ("jal", "jalr", "auipc") or (
            op == "mv" and args.startswith(("a0,", "a1,", "a2,"))
        ):
            yield "slow"
        elif op in BRANCH:
            yield "slow" if op in ("beqz", "bnez") else "checks"
        elif op == "j" or op in ("sub", "sltu", "sltiu", "lui", "li", "addi"):
            yield "checks"
        elif op == "add":
            yield "address"
        else:
            yield "work"
        if op == "j" or op in BRANCH or op == "ret":
            path = CodePath.NORMAL


def report(built, sites, linked, text):
    excluded = range(*DATA.get(built.name, (0, 0)))
    maps = {}
    counts = Counter()
    work_ops = Counter()
    frame = Counter()
    spills = Counter()
    function = ""
    rows = []
    translated = False
    kind = "runtime"
    length = locations = missing = 0
    expected = None

    def flush():
        for row, category in zip(rows, classify(rows), strict=True):
            counts[category] += 1
            if category == "work":
                work_ops[row[2]] += 1
            if category == "frame":
                frame[row[1]] += 1
            if category == "spills":
                spills[function] += 1
        rows.clear()

    cmd = ["riscv32-esp-elf-objdump", "-dlz", "-j", ".text", built / "mod/module.elf"]
    with subprocess.Popen(cmd, stdout=subprocess.PIPE, text=True) as proc:
        for line in proc.stdout:
            if match := INSN.match(line):
                addr, word, op, args = match.groups()
                pc = int(addr, 16)
                if expected is not None and pc != expected:
                    raise ValueError(
                        f"{built.name}: expected instruction at {expected:x}, got {pc:x}"
                    )
                expected = pc + len(word) // 2
                length += len(word) // 2
                if kind is None:
                    missing += 1
                rows.append((pc, kind or "frame", op, args))
            elif match := FUNCTION.match(line):
                flush()
                function = match[1].split(".")[0]
                translated = bool(re.fullmatch(r"aot_f\d+", function))
                kind = None if translated else "runtime"
            elif (
                translated
                and ":" in line
                and (match := SOURCE.match(line.rsplit("/", 1)[-1]))
            ):
                name, num = match.groups()
                if name not in maps:
                    maps[name] = line_kinds(built / "src" / name, excluded)
                kind = maps[name][int(num)]
                locations += 1
        flush()
        if (
            proc.wait()
            or not locations
            or sum(counts[key] for key in CATEGORIES) != linked
            or length != text
        ):
            raise ValueError(
                f"{built.name}: incomplete line attribution {counts.total()}/{linked}, {length}/{text} bytes, {locations} locations"
            )
    return [
        f"{built.name} module attribution, RV counts / {sites} x86, {missing} without location charged to frame",
        *(
            f"  {key} {counts[key]}/{sites} = {counts[key] / sites:.5f}"
            for key in CATEGORIES
        ),
        "  frequent work instructions "
        + ", ".join(f"{op} {n}" for op, n in work_ops.most_common(10)),
        "  frame detail " + ", ".join(f"{key} {n}" for key, n in frame.most_common()),
        "  spills by function "
        + ", ".join(f"{key} {n}" for key, n in spills.most_common(10)),
    ]
