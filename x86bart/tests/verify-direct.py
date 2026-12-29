import argparse
import bisect
import hashlib
import os
import re
import shutil
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

bart = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument("build", type=Path)
parser.add_argument("cle", type=Path)
parser.add_argument("ir", type=Path)
parser.add_argument("--all", action="store_true")
parser.add_argument("--apart", action="store_true", help="start a function between the instructions of each interrupt shadow")
parser.add_argument("--most", type=int, default=2, help="the size limit for frinc as a multiple of the program")
args = parser.parse_args()
frinc = args.build.resolve() / "frinc/frinc"
work = args.build.resolve() / "direct" / (args.ir.stem + "-apart" * args.apart)
work.mkdir(parents=True, exist_ok=True)
if not shutil.which("riscv32-esp-elf-gcc"):
    gcc = max((Path.home() / ".espressif/tools/riscv32-esp-elf").glob("*/*/bin/riscv32-esp-elf-gcc"))
    os.environ["PATH"] = str(gcc.parent) + os.pathsep + os.environ["PATH"]
PARTS = max(4, os.cpu_count() or 4)
segments = re.search(r"^segments [1-9]\d*( flat32)?$", args.ir.read_text(), re.MULTILINE)
flat = segments is not None and segments[1] is not None
paged = segments is not None and not flat
flags = ["-O1", "-w", "-std=gnu17", "-fno-strict-aliasing", "-DAOT_STORE_TO=({ extern u32 aot_store_to; aot_store_to; })", "-I", ".", "-I", bart / "runtime"]


def run(*command):
    subprocess.run(command, cwd=work, check=True)


def fresh(name, inputs, extra=""):
    digest = hashlib.sha256(extra.encode())
    for path in inputs:
        digest.update(Path(path).read_bytes())
    stamp = work / f"{name}.stamp"
    if stamp.exists() and stamp.read_text() == digest.hexdigest():
        return None
    stamp.unlink(missing_ok=True)
    return lambda: stamp.write_text(digest.hexdigest())


def find_shadows(text):
    parts = re.split(r"^(?=block )", text, flags=re.MULTILINE)
    index = {int(part.split()[1], 16): i for i, part in enumerate(parts) if part.startswith("block ")}
    after = {}
    for key, i in index.items():
        if re.search(r"^  (native_sti|setenv sel2|system 2|system 17) ", parts[i], re.MULTILINE):
            after[key] = int(re.findall(r"^  jump (\w+)", parts[i], re.MULTILINE)[-1], 16)
    return parts, index, after


def find_patched(text):
    found = {}
    for part in re.split(r"^(?=block )", text, flags=re.MULTILINE):
        words = re.findall(r"^  add 32 t0 %cs_base \$(\w+)\n  load 32 t1 t0 (\d+)u\n  brcond 32 ne t1 \$(\w+) ", part, re.MULTILINE)
        if words:
            found[part.split()[1]] = " ".join([words[0][0], str(int(words[0][1]) // 8), str(len(words)), *(word for _, _, word in words)])
    return found


def set_apart(text):
    parts, index, after = find_shadows(text)
    for to in after.values():
        head, body = parts[index[to]].split("\n", 1)
        words = head.split()
        words[5] = "1"
        parts[index[to]] = " ".join(words) + "\n" + body
    return "".join(parts)


def keep_shadows(text, starts):
    parts, index, after = find_shadows(text)
    left, again = dict(after), True
    while again:
        again = False
        for key, to in list(left.items()):
            first = re.split(r"^  insn ", parts[index[to]], flags=re.MULTILINE)
            if bisect.bisect(starts, key) == bisect.bisect(starts, to) and not re.search(r"^  (interp|port_read|port_write) ", "\n".join(first[:2]), re.MULTILINE):
                continue
            head, *body = parts[index[key]].rsplit("  insn ", 1)
            if body:
                ip, lazy = body[0].split("\n")[0].split()
                sync = f"  mov 32 %cc_op ${int(lazy):x}\n" if int(lazy) else ""
                parts[index[key]] = f"{head}  insn {ip} {lazy}\n{sync}  interp {ip}\nend\n"
            else:
                words = head.split("\n")[0].split()
                words[2] = "interp"
                parts[index[key]] = f"{' '.join(words)}\n  interp {key & 0xffff:x}\nend\n"
            del left[key]
            again = True
    return "".join(parts), after


def shapes_of(text):
    lines = []
    for turn in re.findall(r"^block ffff0000 .*?^  label 1$", text, re.MULTILINE | re.DOTALL):
        for part in re.split(r"^  label \d+$", turn.split("  mov 32 t1 %eip\n")[1], flags=re.MULTILINE):
            known = {}
            for at, kind, by, value in re.findall(r"^  peek 32 t2 t0 (\w+) 32u\n(?:  (shl|and) 32 t2 t2 \$(\w+)\n)?  brcond 32 ne t2 \$(\w+) ", part, re.MULTILINE):
                up, mask = int(by, 16) if kind == "shl" else 0, int(by, 16) if kind == "and" else 0xffffffff
                known.update({int(at, 16) + i: int(value, 16) >> up >> 8 * i & 255 for i in range(4 - up // 8) if mask >> 8 * i & 255})
            if known:
                size = re.search(r"^  add 32 t0 t0 \$(\w+)$", part, re.MULTILINE)
                size = int(size[1], 16) if size else max(known) + 1
                lines.append(" ".join([str(size), str(int("leave" in part)), *(f"{known.get(i, 0):x} {int(i not in known)}" for i in range(size))]) + "\n")
    return "".join(lines)


FLAT_RULES = '''#include "aot_gen.h"
#undef SEG
#define SEG(g, off, k, wr) do { if ((s->ok[g][wr][k] < 0xfffffffdu || (g) == 1 || (g) > 3) && (u32)(off) >= s->ok[g][wr][k]) goto interp; } while (0)
'''
FLAT_EMIT = '''#include <stdlib.h>
#include "cle.h"
#include "file.h"
#include "qgen.h"
int main(int argc, char **argv)
{
    size_t size;
    struct cle_file c;
    uint8_t *data = argc == 4 ? read_file(argv[1], &size) : NULL;
    if (!data || cle_file_read(data, size, &c)) return 2;
    const uint8_t **image = calloc(c.nsegment, sizeof *image);
    for (uint32_t i = 0, at = 0; i < c.nsegment; at += cle_u32(c.segment + 4 * i++)) image[i] = c.image + at;
    return qgen_emit(argv[2], argv[3], -1, false, image);
}
'''


def live_of(text):
    live, segment = set(), 0
    for words in map(str.split, text.splitlines()):
        if words and words[0] == "block":
            segment = int(words[1], 16) & (0xfff00000 if flat else 0xffff0000)
        elif words and words[0] in ("fetch", "fetch_to"):
            live.update(segment + int(words[3], 16) + i for i in range(int(words[4][:-1]) // 8))
    return live


def spans_of(text):
    lines, key, live = [], 0, live_of(text)

    def add(start, end):
        cuts = [start - 1, *(at for at in range(start, end) if at in live), end]
        lines.extend(f"{key} {a + 1:x} {b:x}\n" for a, b in zip(cuts, cuts[1:]) if a + 1 < b)

    for words in map(str.split, text.splitlines()):
        if words and words[0] == "block":
            key = None if words[2] == "interp" else words[1]
            if key:
                add(int(words[1], 16), int(words[3], 16))
        elif words and words[0] == "covers" and key:
            add(int(words[1], 16), int(words[2], 16))
    return "".join(lines)


source_ir = args.ir.resolve()
if args.apart:
    (work / "apart.ir").write_text(set_apart(source_ir.read_text()))
    source_ir = work / "apart.ir"
headers = sorted((bart / "runtime").glob("*.h"))
emitter = [bart / "qgen/src" / name for name in ("emit-main.c", "emit.c")] + [bart / "ir/ir.c"]
done = fresh("c", [Path(__file__).resolve(), source_ir, *emitter, bart / "ir/ir.h", bart / "runtime/aot_rt.c", *headers])
if done:
    if flat:
        (work / "flat-emit.c").write_text(FLAT_EMIT)
    if segments:
        (work / "spans").write_text(spans_of(source_ir.read_text()))
    if flat:
        emitter[0:1] = ["flat-emit.c", bart / "cle/cle-file.c", bart / "cle/file.c"]
    emit = ["./qgen-emit", *[args.cle.resolve()] * flat]
    run("cc", "-O2", "-w", "-I", bart / "ir", "-I", bart / "qgen/src", "-I", bart / "cle", *emitter, "-o", "qgen-emit")
    (work / "whole").mkdir(exist_ok=True)
    run(*emit, source_ir, "whole")
    starts = {int(f): int(key, 16) for key, f in reversed(
        re.findall(r"^E\((\w+), (\d+), \d+\)", (work / "whole/aot_tab.inc").read_text(), re.MULTILINE))}
    shutil.rmtree(work / "whole")
    patched = find_patched(source_ir.read_text())
    text, pairs = keep_shadows(source_ir.read_text(), [starts[f] for f in sorted(starts)])
    lines, keys = [], []
    for line in text.splitlines():
        words = line.split()
        if words and words[0] == "block":
            words[5] = "1"
            keys.append([words[1], words[4] if words[2] != "rep" or int(words[1], 16) in pairs else "0", pairs.get(int(words[1], 16), 0), int(words[3], 16) - int(words[1], 16)])
            line = " ".join(words)
        lines.append(line)
    (work / "each.ir").write_text("\n".join(lines) + "\n")
    (work / "keys").write_text("".join(f"{key} {count} {after:x} {size} {patched.get(key, '0 0 0')}\n" for key, count, after, size in keys))
    (work / "shapes").write_text(shapes_of(source_ir.read_text()))
    run(*emit, "each.ir", ".")
    for source in work.glob("aot_gen*.c") if flat else ():
        source.write_text(source.read_text().replace('#include "aot_gen.h"\n', FLAT_RULES, 1))
    entries = re.findall(r"^E\(\w+, (\d+), (\d+)\)", (work / "aot_tab.inc").read_text(), re.MULTILINE)
    if [(int(f), int(e)) for f, e in entries] != [(i, 0) for i in range(len(keys))]:
        sys.exit("The C back end did not give each block its own function")
    names = ",".join(f"aot_f{i}" for i in range(len(entries)))
    (work / "table.c").write_text(f'#include "aot_gen.h"\nAotFn *const aot_fn[] = {{{names}}};\n')
    sources = [*(f"aot_gen{i}.c" for i in range(16)), "table.c", bart / "runtime/aot_rt.c"]
    with ThreadPoolExecutor(PARTS) as pool:
        list(pool.map(lambda source: run("clang", *flags, *["-DAOT_PAGED"] * paged, "-c", source, "-o", Path(source).stem + ".o"), sources))
    done()

files = work / "files"
files.mkdir(exist_ok=True)
bartfile = work / f"{args.ir.stem}.bart"


def build(name, to, ir):
    done = fresh(name, [frinc, args.cle, ir, bart / "runtime/aot_rt.c", *headers])
    if done or not to.exists():
        run(frinc, "--backend=direct", f"--most={args.most}", "-w", files, "-o", to, args.cle.resolve(), ir)
        (done or (lambda: None))()


start = time.monotonic()
build("bartfile", bartfile, source_ir)
built = f"{time.monotonic() - start:.2f}s"

source = Path(__file__).with_suffix(".c").resolve()
readers = [bart / "frinc/bartfile-dos.c", bart / "cle/cle-file.c", bart / "cle/file.c"]
done = fresh("check", [source, *readers, *headers, bart / "modules/rv32.h", bart / "modules/abi.h",
                       bart / "frinc/bartfile.h", bart / "frinc/bartfile-dos.h", work / "c.stamp"])
if done:
    run("clang", "-O2", *flags[1:], "-I", bart / "frinc", "-I", bart / "cle", source, *readers,
        *sorted(work.glob("aot_gen*.o")), "table.o", "aot_rt.o", "-o", "check")
    done()

tries, every = (40, 1) if args.all else (6, 24) if segments else (6, 2)
guarded = sum(1 << i for i, name in enumerate(("es", "cs", "ss", "ds")) if name != "cs" and f"%{name}_base" in args.ir.read_text())


def compare(planted, bartfile=bartfile, tries=tries, every=every):
    commands = [["./check", bartfile, args.cle.resolve(), "keys", str(part), str(PARTS), str(tries), str(every), planted, "spans", str(guarded), str(int(paged)), "shapes"]
                for part in range(PARTS)]
    with ThreadPoolExecutor(PARTS) as pool:
        return list(pool.map(lambda c: subprocess.run(c, check=False, cwd=work, capture_output=True, text=True, timeout=600), commands))


def mismatches_in(results):
    return sum(int(m[1]) for r in results if (m := re.search(r"^RESULT \d+ \d+ (\d+)", r.stdout, re.MULTILINE)))


def nothing_planted(results):
    return "NOTHING PLANTED" in results[0].stdout


def loops_caught(kind):
    caught = []
    while not nothing_planted(results := compare(str(-kind - len(caught) - 1), tries=40, every=1)):
        caught.append(mismatches_in(results) > 0)
    return caught


def changed_ports(name, pattern, change):
    text, count = re.subn(pattern, change, source_ir.read_text(), flags=re.MULTILINE)
    if not count:
        return None
    ir, wrong = work / f"{name}.ir", work / f"{name}.bart"
    ir.write_text(text)
    build(name, wrong, ir)
    return mismatches_in(compare("0", wrong, 4, 1))


proof = work / ("all.txt" if args.all else "sample.txt")
good = compare("0")
text, total = "", [0] * 26
for result in good:
    text += result.stdout + result.stderr
    found = re.search(r"^RESULT ([\d ]+)$", result.stdout, re.MULTILINE)
    if not found:
        proof.write_text(text)
        sys.exit(f"{text[-1200:]}\nThe comparison ended with status {result.returncode}. Proof: {proof}")
    total = [a + int(b) for a, b in zip(total, found[1].split())]
blocks, runs, wrong, heads, guards, *exits, shadows, native, joined, crossings, refusals, stacks, returns, tags, straight, beyond, near, far, pieces, stopped, quick, quick_tries, served, points = total
caught = next(filter(None, (mismatches_in(compare(str(number))) for number in range(1, 9))), 0)
runs_caught = [next(filter(None, (mismatches_in(compare(str(-number - kind))) for number in range(1, 5))), 0) for kind in (0, 100)]
if nothing_planted(compare("-101")):
    runs_caught[1] = "no shared run to plant it in"
loops, twins = loops_caught(1000), loops_caught(2000)
ports = {name: changed_ports(name, r"^(  port_(?:read|write)) (\d) (\S+)", change) for name, change in (
    ("wrong-number", r"\1 \2 $77"), ("wrong-size", lambda m: f"{m[1]} {1 if m[2] == '2' else 2} {m[3]}"))}
report = f"""Bartfile {bartfile.stat().st_size} bytes, built in {built}
Compared {blocks} blocks in {runs} runs, {wrong} mismatches
Exits: leave {exits[0]}, next block {exits[1]}, interpreter {exits[2]}
Loop and function starts {heads}, of these {guards} check their function
Interrupt shadows {shadows}, of these {native} native, in {joined} runs the steps ran out between their instructions
Accesses over the end of a page {crossings}, interpreter without an access {refusals}, stores to a patched operand {tags}, through the table of linear pages {straight}, of these above 16 MB {beyond}
Ranges with one check: {near} in place, {far} refused
Blocks run on a stack with a base and a limit {stacks}, interrupt returns of a flat program {returns // PARTS}
Built code: {pieces} instructions, in {stopped} runs the steps ran out
Fast versions: {quick} of {quick_tries} runs stayed in the fast version
VGA in the Bank: {served} register writes, {points} bytes through the write registers
Planted wrong instruction: {caught} mismatches
Planted wrong instruction in a shared run: {runs_caught[0]} mismatches, wrong way back: {runs_caught[1]}
Planted wrong way back of a loop that holds its pages: caught in {sum(loops)} of {len(loops)} loops, in {sum(twins)} of {len(twins)} open versions
Planted wrong port number: {ports['wrong-number']}, wrong port size: {ports['wrong-size']}
"""
mismatches = "\n".join(line for line in text.splitlines() if not line.startswith("RESULT"))
proof.write_text(report + mismatches + "\n")
print(report + mismatches[:3000])
print(f"Proof: {proof}")
sys.exit(wrong != 0 or (returns and not stacks) or caught == 0 or 0 in ports.values() or any(found and not any(found) for found in (loops, twins)))
