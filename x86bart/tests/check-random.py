import argparse
import json
import multiprocessing
import random
import re
import struct
import subprocess
import sys
import tempfile
import time
from functools import lru_cache
from pathlib import Path

parser = argparse.ArgumentParser(description="Compare random programs, translated and interpreted")
parser.add_argument("build", type=Path)
parser.add_argument("programs", type=int)
parser.add_argument("--seed", type=int, default=random.SystemRandom().getrandbits(32))
args = parser.parse_args()
build = args.build.resolve()
sys.path[:0] = [str(build / f"runtime/_deps/{name}-src") for name in ("hypothesis", "sortedcontainers")]
from hypothesis import HealthCheck, Phase, given, seed, settings, strategies as st
from hypothesis.configuration import set_hypothesis_home_dir
from hypothesis.database import DirectoryBasedExampleDatabase
from hypothesis.internal.conjecture import engine

TOOLS = [build / name for name in ("runtime/random-programs", "frinc/cle/clets", "_deps/qemu-src/build/qgen", "frinc/frinc")]
SNIPPETS, REDUCE_SECONDS, KEY = 110, 30, b"random programs"
engine.BUFFER_SIZE = 1 << 16
ALL = "CPAZSO"
BIT = dict(C=1, P=4, A=16, Z=64, S=128, O=2048)
READS = dict(o="O", c="C", z="Z", be="CZ", s="S", p="P", l="SO", le="SOZ")
CONDITIONS = [n + c for c in READS for n in ("", "n")]
WIDE = ["ax", "bx", "si", "di", "bp", "cx", "dx"]
REGISTERS = {8: ["al", "cl", "dl", "bl", "ah", "ch", "dh", "bh"], 16: WIDE, 32: ["e" + r for r in WIDE]}
SIZE = {8: "byte", 16: "word", 32: "dword"}
EDGES = [0, 1, 2, 0x7F, 0x80, 0xFF, 0x7FFF, 0x8000, 0xFFFF, 0x10000, 0x7FFFFFFF, 0x80000000, 0x80000001, 0xFFFFFFFE, 0xFFFFFFFF, 0xFFFF8000,
         0x00FF00FF, 0x12345678]
PROLOGUE = {False: """bits 16
%define DATA 0x7000
org 0x100
xor ax,ax
mov es,ax
mov word [es:0],divide
mov [es:2],cs
jmp near done0
divide: pop word [cs:DATA+0xf04]
add sp,4
jmp near [cs:DATA+0xf00]
%macro log 2
pushf
pop ax
and ax,%2
mov [DATA+0x1000+%1*44+32],ax
mov ax,[DATA+0xf04]
mov [DATA+0x1000+%1*44+36],ax
%endmacro
%macro reset 0
mov ax,cs
mov ss,ax
mov sp,0xff00
mov ds,ax
mov es,ax
%endmacro
""", True: """bits 32
%define DATA 0x5f000
org 0x20000
mov dword [0x3800],0x280000+(divide-$$)
mov dword [0x3804],0x28e00
jmp near done0
divide: pop dword [DATA+0xf04]
add esp,8
jmp near [DATA+0xf00]
%macro log 2
pushfd
pop eax
and eax,%2
mov [DATA+0x1000+%1*44+32],eax
mov eax,[DATA+0xf04]
mov [DATA+0x1000+%1*44+36],eax
%endmacro
%macro reset 0
mov esp,0x5e000
%endmacro
"""}
COMMON = """%macro begin 1
done%1: mov dword [DATA+0xf00],end%1
mov dword [DATA+0xf04],0
%endmacro
%macro end 2
end%1: mov [DATA+0x1000+%1*44],eax
mov [DATA+0x1000+%1*44+4],ecx
mov [DATA+0x1000+%1*44+8],edx
mov [DATA+0x1000+%1*44+12],ebx
mov [DATA+0x1000+%1*44+16],ebp
mov [DATA+0x1000+%1*44+20],esi
mov [DATA+0x1000+%1*44+24],edi
mov [DATA+0x1000+%1*44+28],esp
log %1,%2
mov dx,0x300
in eax,dx
mov [DATA+0x1000+%1*44+40],eax
cld
reset
%endmacro
"""


@lru_cache(None)
def among(choices):
    return st.sampled_from(choices)


@lru_cache(None)
def number(low, high):
    return st.integers(low, high)


class Snippet:
    def __init__(self, draw, flat):
        self.draw, self.flat, self.steps, self.labels = draw, flat, [], 0

    def pick(self, *choices):
        return self.draw(among(choices))

    def chance(self, percent):
        return self.draw(number(0, 99)) >= 100 - percent

    def value(self, bits):
        wide = self.draw(number(0, 0xFFFF)) << 16 | self.draw(number(0, 0xFFFF)) if self.chance(40) else self.pick(*EDGES)
        return wide & (1 << bits) - 1

    def width(self):
        return self.pick(*((32, 32, 16, 8) if self.flat else (16, 16, 8, 32)))

    def register(self, bits):
        return self.pick(*REGISTERS[bits])

    def text(self, *lines):
        self.steps += [(line, "", "", "") for line in lines]

    def add(self, line, reads="", sets="", lost=""):
        self.steps.append((line, reads, sets, lost))

    def memory(self):
        at = f"DATA+{self.draw(number(0, 0xDFF))}"
        forms = (["", "ebx", "esi*4", "edi+ebx*2"] if self.flat else ["", "bx", "si", "bp+di", "bx+si", "edi+eax*2"])
        form = self.pick(*forms)
        for r in form.replace("*2", "").replace("*4", "").split("+"):
            if r:
                self.text(f"mov {r},{self.draw(number(0, 63))}")
        return f"[{form + '+' if form else ''}{at}]"

    def target(self, bits):
        if not self.chance(25):
            return self.register(bits)
        return f"{SIZE[bits]} {self.memory()}"

    def pair(self, bits):
        kind = self.pick("register", "number", "store", "load")
        if kind == "number":
            return f"{self.target(bits)},{self.value(bits)}"
        if kind == "store":
            return f"{self.memory()},{self.register(bits)}"
        return f"{self.register(bits)},{self.memory() if kind == 'load' else self.register(bits)}"

    def arithmetic(self):
        self.add(f"{self.pick('add', 'sub', 'cmp')} {self.pair(self.width())}", sets=ALL)

    def known_values(self):
        self.add(f"{self.pick('add', 'sub')} dx,cx", sets=ALL)

    def negate(self):
        self.add(f"neg {self.target(self.width())}", sets=ALL)

    def logic(self):
        bits = self.width()
        if self.chance(40):
            r = self.register(bits)
            return self.add(f"xor {r},{r}", sets=ALL)
        self.add(f"{self.pick('and', 'or', 'xor')} {self.pair(bits)}", sets=ALL)

    def carry(self):
        self.add(f"{self.pick('adc', 'sbb')} {self.pair(self.width())}", "C", ALL)

    def step(self):
        self.add(f"{self.pick('inc', 'dec')} {self.target(self.width())}", sets="PAZSO")

    def count(self, bits):
        if self.chance(35):
            self.text(f"mov cl,{self.value(8)}")
            return "cl", None
        n = self.pick(1, 2, 3, 4, 7, 8, 9, 15, 16, 17, 24, 31, 0, 32, 33)
        return n, n & 31

    def shift(self):
        bits, name = self.width(), self.pick("shl", "shr", "sar")
        to = self.target(bits)
        text, n = self.count(bits)
        self.add(f"{name} {self.counted(to, text)}", sets=ALL if n else "", lost="" if n in (0, 1) else "O")

    def counted(self, to, text):
        return f"{'dl' if text == 'cl' and to == 'cl' else to},{text}"

    def double_shift(self):
        bits, name = self.pick(16, 32), self.pick("shld", "shrd")
        to, by = self.target(bits), self.register(bits)
        n = self.pick(1, 2, 8, 15, *((16, 31) if bits == 32 else ()))
        if self.chance(35):
            self.text(f"mov cl,{n}")
            return self.add(f"{name} {to},{by},cl", lost="O")
        self.add(f"{name} {to},{by},{n}", sets=ALL, lost="O" * (n > 1))

    def rotate(self):
        bits, name = self.width(), self.pick("rcl", "rcr", "rol", "ror")
        to = self.target(bits)
        text, n = self.count(bits)
        through = name[1] == "c"
        turns = n % (bits + 1) if n and through else n
        sets = "" if not turns else "CO" if turns == 1 else "C"
        self.add(f"{name} {self.counted(to, text)}", "C" * through, sets, "" if n == 0 or turns == 1 else "O")

    def multiply(self):
        kind = self.pick("mul", "imul", "two", "three")
        bits = self.width() if kind in ("mul", "imul") else self.pick(16, 32)
        if kind in ("mul", "imul"):
            line = f"{kind} {self.target(bits)}"
        else:
            to, by = self.register(bits), self.memory() if self.chance(30) else self.register(bits)
            line = f"imul {to},{by}" + (f",{self.pick(2, 3, -1, -128, 1000, -32768)}" if kind == "three" else "")
        self.add(line, sets="CO", lost="SZM")

    def divide(self):
        bits = self.width()
        if self.chance(60):
            self.text({8: "mov ah,0", 16: f"mov dx,{self.pick(0, 1, 0xFFFF)}", 32: f"mov edx,{self.pick(0, 1, 0xFFFFFFFF)}"}[bits])
        elif self.chance(50):
            self.text({8: "cbw", 16: "cwd", 32: "cdq"}[bits])
        by = self.target(bits)
        self.add(f"{self.pick('div', 'idiv')} {by}", lost="Z")

    def decimal(self):
        name = self.pick("daa", "das", "aaa", "aas")
        self.add(name, "AC", ALL, "O" if name[0] == "d" else "OSZP")

    def ascii(self):
        self.add(self.pick("aam", "aad"), sets="SZP")

    def test_flags(self):
        kind = self.pick("jump", "set", "loop", "carry", "stack", "lahf")
        self.labels += 1
        label = f".l{self.labels}"
        if kind == "jump":
            c = self.pick(*CONDITIONS)
            self.add(f"j{c} {label}", READS[c.removeprefix("n")])
            self.pick(self.step, lambda: self.text("not dx"), lambda: self.add("stc", sets="C", lost="?"), self.logic)()
            self.text(f"{label}:")
        elif kind == "set":
            c = self.pick(*CONDITIONS)
            self.add(f"set{c} {self.target(8)}", READS[c.removeprefix("n")])
        elif kind == "loop":
            self.text(f"mov ecx,{self.pick(1, 2, 0)}")
            self.add(f"{self.pick('loope', 'loopne')} {label}", "Z")
            self.text("not dx", f"{label}:")
        elif kind == "carry":
            self.add("salc", "C")
        elif kind == "stack":
            self.add("pushfd" if self.flat else "pushf", ALL)
            self.text(f"pop {self.register(32 if self.flat else 16)}")
        else:
            self.add("lahf", "CPAZS")

    def change_flags(self):
        kind = self.pick("clc", "stc", "cmc", "sahf", "popf")
        if kind == "popf":
            self.push_flags()
        else:
            self.add(kind, "C" if kind == "cmc" else "", "CPAZS" if kind == "sahf" else "C", "?")

    def push_flags(self):
        self.text(f"push {'dword' if self.flat else 'word'} {self.draw(number(0, 0xFFFF)) & 0x8D5 | 2 | self.flat << 9}")
        self.add("popfd" if self.flat else "popf", sets=ALL)

    def string(self):
        name, size = self.pick("movs", "stos", "lods", "cmps", "scas"), self.pick("b", "w", "d")
        wide = self.flat or self.chance(20)
        source, to, other = self.draw(number(0x100, 0xBFF)), self.draw(number(0x100, 0xBFF)), not self.flat and self.chance(25)
        e = "e" if wide else ""
        self.text(f"mov {e}si,DATA+{source}", f"mov {e}di,{'' if other else 'DATA+'}{to}")
        if other:
            self.text("mov dx,0x1700", "mov es,dx")
        if self.chance(30):
            self.text("std")
        compares, prefix = name in ("cmps", "scas"), "a32 " if wide and not self.flat else ""
        if self.chance(60):
            n = self.pick(1, 2, 3, 5, 16, 17, 33, 0)
            self.text(f"mov {e}cx,{n}")
            self.add(f"{prefix}{self.pick('repe', 'repne') if compares else 'rep'} {name}{size}", sets=ALL if compares and n else "")
        else:
            self.add(f"{prefix}{name}{size}", sets=ALL if compares else "")
        self.text("cld", *(["push cs", "pop es"] if other else []))

    def stack(self):
        bits = 32 if self.flat else self.pick(16, 32)
        r, to, sp = self.register(bits), self.register(bits), "esp"
        self.text(*self.pick(
            (f"push {r}", f"pop {to}"),
            (f"push {SIZE[bits]} {self.pick(5, -1, 0x1234)}", f"pop {to}"),
            ("push esp", "pop ebx"),
            (f"push {r}", "push ecx", f"pop {SIZE[bits]} [esp]", f"pop {to}"),
            (f"push {r}", f"push {to}", f"lea esp,[esp+{bits // 8}]", f"pop {to}"),
            (f"push {r}", f"mov {to},[esp]", f"xchg {to},[esp]", f"pop {r}")))

    def segment(self):
        name = self.pick("es", "ds", "fs", "gs")
        if self.flat:
            return self.text(f"push {self.pick('ds', 'es')}", f"pop {name}")
        base = self.pick(0x1700, 0x1000, 0x1701, 0x16FF)
        at, bits = 0x17000 - base * 16 + self.draw(number(0x100, 0xBFF)), self.width()
        if self.chance(20):
            self.text(f"mov word [DATA+0xe10],{at}", f"mov word [DATA+0xe12],{base}", f"l{name} si,[DATA+0xe10]")
        else:
            self.text(f"mov ax,{base}", f"mov {name},ax")
        r = self.register(bits)
        place = f"[{name}:{at}]"
        self.add(f"{self.pick('add', 'cmp')} {self.pick(f'{place},{r}', f'{r},{place}')}", sets=ALL)
        if self.chance(30):
            self.text(f"mov {self.register(16)},{name}")
        self.text("push cs", f"pop {name}")

    def move(self):
        kind = self.pick("mov", "movzx", "movsx", "not", "xchg", "cbw", "cwd")
        if kind == "mov":
            self.text(f"mov {self.pair(self.width())}")
        elif kind in ("movzx", "movsx"):
            self.text(f"{kind} {self.register(32)},{self.target(self.pick(8, 16))}")
        elif kind == "not":
            self.text(f"not {self.target(self.width())}")
        elif kind == "xchg":
            bits = self.width()
            self.text(f"xchg {self.target(bits)},{self.register(bits)}")
        else:
            self.text(kind)

    WRITERS = arithmetic, logic, logic, negate, carry, step, shift, multiply, string, change_flags
    READERS = carry, rotate, rotate, test_flags, test_flags, decimal, string
    OTHERS = divide, double_shift, stack, segment, ascii, arithmetic, move, move

    def build(self):
        self.text(*(f"mov {r},{self.value(32)}" for r in REGISTERS[32]))
        self.pick(self.known_values, self.known_values, self.push_flags, self.arithmetic, self.logic)()
        while self.draw(number(0, 2)):
            self.pick(*self.WRITERS)(self)
            if self.chance(30):
                self.move()
            self.pick(*self.READERS)(self)
            if self.chance(50):
                self.pick(*self.OTHERS)(self)
        return self.steps


@st.composite
def programs(draw, flat):
    snippets = []
    while len(snippets) < SNIPPETS and (draw(number(0, 126)) or draw(number(0, 126))):
        snippets.append(Snippet(draw, flat).build())
    return flat, snippets


def assembly(number, steps):
    lines, unknown, masked, jumped = [f"begin {number}"], set(ALL), set(), {}
    for text, reads, sets, lost in steps:
        if unknown & set(reads):
            lines.append("cmp si,di")
            unknown = set()
        lines.append(text)
        if text.startswith(("div", "idiv")):
            masked |= unknown
        if lost == "?":
            lost = "O" if "M" in unknown else ""
        elif "O" in sets + lost:
            unknown.discard("M")
        unknown = unknown - set(sets) | set(lost)
        if text[0] in "jl" and ".l" in text:
            jumped[text.split()[1] + ":"] = set(unknown)
        unknown |= jumped.get(text, set())
    return "\n".join([*lines, f"end {number},{sum(bit for flag, bit in BIT.items() if flag not in unknown | masked)}", ""])


def linear(code):
    size = len(code)
    pages = (size + 4095) // 4096
    table, page_map = 0x84, 0x9C
    fixups = page_map + 4 * pages
    data = fixups + 4 * (pages + 1)
    header = struct.pack("<2s6x2H30I", b"LE", 3, 0, 0, 0, pages, 1, 0, 1, size, 4096, (size - 1) % 4096 + 1, 0, 0, 0, 0, table, 1, page_map, *[0] * 7, fixups, data,
                         0, 0, 0, 0, data)
    return (header + struct.pack("<6I", size, 0, 0x2005, 1, pages, 0) + b"".join(struct.pack(">I", n + 1 << 8) for n in range(pages)) + bytes(4 * pages + 4) + code)


def run(program):
    flat, snippets = program
    name = "random.386" if flat else "random.com"
    with tempfile.TemporaryDirectory(dir=work.name, ignore_cleanup_errors=True) as folder:
        text = PROLOGUE[flat] + COMMON + "".join(assembly(*s) for s in enumerate(snippets)) + f"done{len(snippets)}: jmp short $\n"
        Path(folder, "random.asm").write_text(text)
        if subprocess.run(["nasm", "-O1", "-f", "bin", "random.asm", "-o", "code.bin"], cwd=folder, capture_output=True).returncode:
            return ["nasm refuses the program"]
        code = Path(folder, "code.bin").read_bytes()
        Path(folder, name).write_bytes(linear(code) if flat else code)
        try:
            done = subprocess.run([*TOOLS, name], cwd=folder, capture_output=True, text=True, errors="replace", timeout=20)
        except subprocess.TimeoutExpired:
            return ["the program does not finish"]
    if done.returncode:
        return [line for line in (done.stdout + done.stderr).splitlines() if line and not line.startswith("BART ")] or [f"exit status {done.returncode}"]
    return []


def search(number):
    program = None

    @seed(args.seed << 16 | number)
    @settings(max_examples=2, deadline=None, phases=[Phase.generate], database=None, suppress_health_check=list(HealthCheck))
    @given(programs(number % 2 == 1))
    def keep(drawn):
        nonlocal program
        program = drawn

    keep()
    return program, run(program)


def kind(found):
    return "" if not found else "translated" if found[0].startswith("translated") else re.sub(r"\b[0-9a-f]*\d[0-9a-f]*\b", "", found[-1])


def reduce(pool, program, found):
    flat, snippets = program
    until, wanted = time.monotonic() + REDUCE_SECONDS, kind(found)

    def smaller(items, build):
        size = len(items)
        while items and time.monotonic() < until:
            parts = [items[:i] + items[i + size:] for i in range(0, len(items), size)]
            results = zip(parts, pool.map(run, [(flat, build(part)) for part in parts], 1))
            fewer = next((part for part, result in results if kind(result) == wanted), None)
            if fewer is None and size == 1:
                break
            items = items if fewer is None else fewer
            size = max(1, min(size // (1 if fewer else 2), len(items)))
        return items

    snippets = smaller(snippets, list)
    steps = smaller([(n, step) for n, steps in enumerate(snippets) for step in steps], lambda left: split(left, len(snippets)))
    for i, (n, step) in enumerate(steps):
        simple = re.sub(r"^(mov \w+),\d+$", r"\1,0", step[0]), *step[1:]
        if simple != step and time.monotonic() < until:
            fewer = [*steps[:i], (n, simple), *steps[i + 1:]]
            if kind(run((flat, split(fewer, len(snippets))))) == wanted:
                steps = fewer
    program = flat, split(steps, len(snippets))
    return program, run(program)


def split(steps, count):
    return [[step for n, step in steps if n == number] for number in range(count)]


def report(origin, program, found):
    print(f"random programs: wrong, {origin}, {'32-bit flat' if program[0] else '16-bit'}")
    print("".join(assembly(*s) for s in enumerate(program[1])), *found[:4], sep="\n")
    sys.exit(1)


if __name__ == "__main__":
    print(f"seed {args.seed}", flush=True)
    set_hypothesis_home_dir(build / "hypothesis")
    stored = DirectoryBasedExampleDatabase(build / "random")
    work = tempfile.TemporaryDirectory(dir=build, ignore_cleanup_errors=True)
    with multiprocessing.get_context("fork").Pool() as pool:
        saved = sorted(stored.fetch(KEY))
        for data, found in zip(saved, pool.map(run, map(json.loads, saved), 1)):
            if found:
                report("a stored program", json.loads(data), found)
            stored.delete(KEY, data)
        results = pool.map(search, range(args.programs), 1)
        failures = [result for result in results if result[1]]
        if failures:
            program, found = reduce(pool, *failures[0])
            stored.save(KEY, json.dumps(program).encode())
            report(f"seed {args.seed}, {len(failures)} of {args.programs} programs", program, found)
    print(f"random programs: ok, seed {args.seed}, {args.programs} programs, {sum(len(p[1]) for p, _ in results)} snippets")
