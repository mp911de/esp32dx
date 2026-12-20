import argparse
import collections
import os
import re
import resource
import runpy
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from concurrent.futures import ProcessPoolExecutor
from functools import partial
from pathlib import Path

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path[:0] = [str(ROOT / "x86bart/tools"), str(ROOT / "firmware/native")]
import dosblocks  # noqa: E402

gather = runpy.run_path(str(HERE / "check-cle.py"), run_name="gather")["gather"]
SEGMENT = 0x2000
SEGMENTS = (SEGMENT, 0x3900, 0x6B70)
HIGH = 0xF000
FILES = [f"aot_gen{i}.c" for i in range(16)] + ["aot_tab.inc", "aot_cfg.h"]
FLAGS = ([], ["--short-final-page"], ["--dos-primary"], ["--short-final-page", "--dos-primary"])


def run(command, **options):
    done = subprocess.run([str(c) for c in command], capture_output=True, timeout=600, **options)
    if done.returncode not in (0, 1):
        raise RuntimeError(f"{command}: exit {done.returncode}, {done.stderr[-300:]!r}")
    return done


def layout(args, data, suffix, work):
    path = work / f"program{suffix}"
    path.write_bytes(data)
    done = run([args.frinc, "driver", path])
    if not done.returncode:
        roots = [int(x, 16) for x in done.stdout.split()]
        return bytearray(data), 0, list(dict.fromkeys((0, r) for r in roots)), []
    for flags in FLAGS:
        image, table = work / "image", work / "table"
        if run([args.frinc, "load", path, image, table, *flags]).returncode:
            continue
        lines = [line.split() for line in table.read_text().splitlines()]
        origin = int(lines[0][1], 16) - SEGMENT * 16
        loaded = bytearray(image.read_bytes())
        entries = [((int(lines[1][1], 16) - SEGMENT) & 65535, int(lines[1][2], 16))]
        fixups = [int(line[0], 16) for line in lines[2:]]
        if data[:2] == b"MZ":
            path = work / "inner"
            path.write_bytes(loaded)
            inner = run([args.frinc, "driver", path])
            if not inner.returncode:
                entries += [(0, int(x, 16)) for x in inner.stdout.split()]
        for at in fixups:
            word = struct.unpack_from("<H", loaded, at)[0]
            struct.pack_into("<H", loaded, at, (word - SEGMENT) & 65535)
        return loaded, origin, list(dict.fromkeys(entries)), fixups
    return None


def described(cle):
    origin, size, nfixup, nentry = struct.unpack_from("<4I", cle)
    at = 16 + size
    fixups = list(struct.unpack_from(f"<{nfixup}I", cle, at))
    entries = [(s, o) for o, s in struct.iter_unpack("<HH", cle[at + 4 * nfixup : -4])]
    good = zlib.crc32(cle[:-4]) == struct.unpack("<I", cle[-4:])[0] and nentry == len(entries)
    return good, bytearray(cle[16:at]), origin, entries, fixups


def environment(args, folder, memory, rows):
    folder.mkdir(parents=True)
    (folder / "mem").write_bytes(memory)
    (folder / "list").write_text("\n".join(rows) + "\n")
    env = dict(os.environ, AOT_MEM=str(folder / "mem"), AOT_LIST=str(folder / "list"), AOT_OUT=str(folder))
    done = run([args.qgen, "-accel", "tcg", "-M", "isapc", "-cpu", "486", "-L", args.bios, "-display", "none", "-S", "-nodefaults"], env=env)
    if done.returncode:
        return None
    return (folder / "aot.ir").read_bytes()


def driver_loop(args, work, loaded, segment):
    image, origin, entries, fixups = loaded
    lo = segment * 16 + origin
    memory = bytearray(0x110000)
    memory[lo : lo + len(image)] = image
    for at in fixups:
        word = struct.unpack_from("<H", memory, lo + at)[0]
        struct.pack_into("<H", memory, lo + at, (word + segment) & 65535)
    head = [f"range {lo:x} {lo + len(image):x}"] + [f"fixup {(lo + f) >> 4:x} {(lo + f) & 15:x}" for f in fixups]
    given = [("proc", (s + segment) & 65535, o) for s, o in entries]
    first = environment(args, work / "discover", memory, head + [f"{k} {s:x} {o:x}" for k, s, o in given])
    if first is None:
        return None
    code = "\n".join((work / "discover" / f"aot_gen{i}.c").read_text() for i in range(16))
    keys = sorted({int(k, 16) for k in re.findall(r"^L([0-9a-f]{8}):", code, re.MULTILINE)})
    try:
        continuations = {target for _, target in dosblocks.shadow_pairs(code)}
    except ValueError:
        return None

    def rows():
        return [("entry" if k in continuations else "proc", k >> 16, k & 65535) for k in keys]

    def lines(found):
        return head + [f"{k} {s:x} {o:x}" for k, s, o in found]

    if len(keys) > 1024:
        if environment(args, work / "layout", memory, lines(rows())) is None:
            return None
        found, spans = [], {}
        for line in (work / "layout/aot_tab.inc").read_text().splitlines():
            values = [int(v, 0) for v in re.findall(r"0x[0-9a-f]+|\d+", line)]
            if line[0] == "E":
                found.append(values)
            else:
                spans[values[0]] = values[1:]
        previous = (None, None)
        for key, function, _ in sorted(found):
            if (key >> 16, spans[function][0]) == previous:
                continuations.add(key)
            previous = (key >> 16, spans[function][1])
    final = environment(args, work / "code", memory, lines(rows()))
    if final is None:
        return None
    return {"entries": (given, first), "final": (rows(), final), "blocks": len(keys)}


def filled(args, marked, segment, out):
    done = run([args.lisa, marked, out, "--tier", "0", "--base", hex(segment)])
    return None if done.returncode else out.read_bytes()


def emitted(args, marked, segment, folder):
    folder.mkdir()
    if run([args.emit, marked, folder, "--base", hex(segment)]).returncode:
        return None
    return [(folder / name).read_bytes() for name in FILES]


def program(code, fixup):
    header = struct.pack("<2s13H", b"MZ", (32 + len(code)) % 512, 1, 1, 2, 0, 0xFFFF, 0, 0x100, 0, 0, 0, 28, 0)
    return header + struct.pack("<HH", fixup, 0) + code


def fallback(args, work):
    count, failures = collections.Counter(), []
    cases = (
        ("xor ax,ax / mov ax,SEG", "31c0b8050050f4", 3, 0, 0),
        ("xor eax,eax / mov ax,SEG", "6631c0b8050050f4", 4, 1, 1),
        ("xor eax,eax / mov eax,SEG", "6631c066b80500000050f4", 5, 1, 0),
        ("mov ax,SEG that wraps", "b8003050f4", 1, 0, 0),
    )
    for index, (name, code, at, exits, folded) in enumerate(cases):
        folder = work / f"case{index}"
        folder.mkdir()
        data = program(bytes.fromhex(code), at)
        (folder / "program.exe").write_bytes(data)
        cle, marked = folder / "program.cle", folder / "marked.ir"
        run([args.clets, folder / "program.exe", "-o", cle])
        done = run([args.qgen, cle, "-o", marked])
        count["fallback programs"] += 1
        if done.returncode:
            failures.append(f"{name}: qgen exit {done.returncode} {done.stderr.decode()[-200:]}")
            continue
        text = marked.read_text()
        lines = [line for line in done.stderr.decode().splitlines() if line.startswith("unmarked")]
        if f"\nreloc_exits {exits}\n" not in text or len(lines) != folded:
            failures.append(f"{name}: expected {exits} interpreted and {folded} from the fallback")
        if exits:
            count["fallback programs sent to the interpreter"] += 1
            if re.search(r"\$[0-9a-f]*005\b", text):
                failures.append(f"{name}: a segment value is in the IR without a mark")
            continue
        loaded = layout(args, data, ".exe", folder)
        for segment in (*SEGMENTS, HIGH):
            reference = driver_loop(args, folder / f"{segment:x}", loaded, segment)
            if reference is None or filled(args, marked, segment, folder / "filled.ir") != reference["final"][1]:
                failures.append(f"{name} {segment:x}: filled IR differs")
            else:
                count["fallback programs filled IR compared"] += 1
    return count, failures


def plain_far(args, work):
    folder = work / "far"
    folder.mkdir()
    (folder / "program.exe").write_bytes(program(bytes.fromhex("7405ea07000020f40000"), 8))
    cle, marked = folder / "program.cle", folder / "marked.ir"
    run([args.clets, folder / "program.exe", "-o", cle])
    count, failures = collections.Counter({"plain far target programs": 1}), []
    done = run([args.qgen, cle, "-o", marked])
    (folder / "code").mkdir()
    if done.returncode or run([args.emit, marked, folder / "code"]).returncode:
        return count, ["plain far target: not translated"]
    code = "".join((folder / "code" / f"aot_gen{i}.c").read_text() for i in range(16))
    if "L20000007:" not in code:
        failures.append("plain far target: no block at the offset the case needs")
    if not re.search(r"cs_base = 0x20000u;\s+eip = 0x7u;\s+JUMP_OUT\(0x7\);", code):
        failures.append("plain far target: the C links to the block at the build address")
    return count, failures


def com(*parts):
    image = bytearray(0xFF00)
    for offset, code in parts:
        image[offset - 0x100 : offset - 0x100 + len(code)] = code
    return bytes(image)


def translated(args, folder, data, suffix):
    folder.mkdir()
    source, cle, marked = folder / f"program{suffix}", folder / "program.cle", folder / "marked.ir"
    source.write_bytes(data)
    run([args.clets, source, "-o", cle], check=True)
    run([args.qgen, cle, "-o", marked], check=True)
    return cle, marked


def limited():
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (64, 64))


def guards(args, work):
    count, failures = collections.Counter(), []
    for index, code in enumerate(("6766f3a5f4", "6667f3a5f4", "66f367a5f4")):
        _, marked = translated(args, work / f"prefix{index}", program(bytes.fromhex(code) + bytes(8), 8), ".exe")
        count["prefix orders"] += 1
        text = marked.read_text()
        if not re.search(r"^block 20000000 interp ", text, re.M) or "\n  rep " in text:
            failures.append(f"prefixes {code}: not sent to the interpreter")
    wraps = (("NOP at FFFF", 0xFFFF, "90"), ("POPF at FFFF", 0xFFFF, "9d"), ("XOR across FFFF", 0xFFFE, "31c0"))
    for index, (name, at, code) in enumerate(wraps):
        data = com((0x100, b"\xe9" + struct.pack("<H", at - 0x103)), (at, bytes.fromhex(code)))
        _, marked = translated(args, work / f"wrap{index}", data, ".com")
        count["instructions at offset FFFF"] += 1
        for key, kind, following in re.findall(r"^block ([0-9a-f]{8}) (\S+) ([0-9a-f]{8})", marked.read_text(), re.M):
            if int(following, 16) & 0xFFFF <= int(key, 16) & 0xFFFF:
                failures.append(f"{name}: {kind} block {key} ends at {following}")

    folder = work / "functions"
    folder.mkdir()
    for functions in (65535, 65536):
        blocks = "".join(f"block {n << 16:08x} interp {(n << 16) + 1:08x} 1 1 1\n  interp 0\nend\n" for n in range(functions))
        (folder / "many.ir").write_text(f"bart-ir 1\nrange 0 100000\nreloc_exits 0\n{blocks}blocks {functions}\n")
        out = folder / str(functions)
        out.mkdir()
        done = run([args.emit, folder / "many.ir", out])
        count["function limit cases"] += 1
        if (done.returncode == 0) != (functions == 65535):
            failures.append(f"{functions} functions: qgen-emit exit {done.returncode}")

    cle, marked = translated(args, work / "publish", program(bytes.fromhex("31c0" * 40 + "f4") + bytes(16), 90), ".exe")
    folder = work / "publish"
    out = folder / "junk.ir"
    for value in ("123junk", "0x10000", ""):
        done = subprocess.run([str(args.lisa), str(marked), str(out), "--tier", "0", "--base", value], capture_output=True, timeout=600)
        count["bad segments"] += 1
        if not done.returncode or out.exists():
            failures.append(f"lisa --base {value!r}: accepted")
        out.unlink(missing_ok=True)
    for name, source, command in (
        ("lisa", marked, lambda p: [args.lisa, p, p, "--tier", "0"]),
        ("qgen", cle, lambda p: [args.qgen, p, "-o", p]),
        ("clets", folder / "program.exe", lambda p: [args.clets, p, "-o", p]),
    ):
        same = folder / f"same-{name}{source.suffix}"
        original = source.read_bytes()
        same.write_bytes(original)
        done = run(command(same), preexec_fn=limited)
        count["failed writes over the input"] += 1
        left = sorted(p.name for p in folder.glob(f"same-{name}*"))
        if not done.returncode or not same.exists() or same.read_bytes() != original or left != [same.name]:
            failures.append(f"{name}: a failed write over its input changed it or left files, exit {done.returncode}")
    return count, failures


def check(args, item):
    number, name, suffix, data = item
    count, failures, large = collections.Counter(), [], []
    cle = args.out / "cle" / f"{number}.cle"
    with tempfile.TemporaryDirectory(dir=args.out) as folder:
        work = Path(folder)
        source = work / f"program{suffix}"
        source.write_bytes(data)
        written = run([args.clets, source, "-o", cle])
        loaded = layout(args, data, suffix, work)
        if written.returncode or loaded is None:
            if written.returncode and cle.exists():
                failures.append(f"{name}: clets left output after rejecting input")
            elif bool(written.returncode) != (loaded is None):
                failures.append(f"{name}: clets and frinc disagree on acceptance")
                count["programs only one of clets and frinc reads"] += 1
            else:
                count["files rejected by both"] += 1
            return count, failures, large
        count["programs"] += 1
        good, image, origin, entries, fixups = described(cle.read_bytes())
        if not good or (image, origin, entries, fixups) != (loaded[0], loaded[1], loaded[2], sorted(loaded[3])):
            failures.append(f"{name}: CLE file differs from what frinc loads")
        count["CLE files compared with frinc"] += 1
        marked = work / "marked.ir"
        done = run([args.qgen, cle, "-o", marked])
        text = marked.read_text() if not done.returncode else ""
        identity = work / "identity.ir"
        if not text or run([args.lisa, marked, identity, "--tier", "0"]).returncode or identity.read_bytes() != marked.read_bytes():
            return count, [f"{name}: QGen or tier 0 identity failed, {done.stderr[-200:]!r}"], large
        count["tier 0 identities"] += 1
        count["IR instructions"] += sum(int(line.split()[4]) for line in text.splitlines() if line.startswith("block "))
        for line in done.stderr.decode(errors="replace").splitlines():
            if line.startswith("unmarked"):
                count["instructions the fallback sends to the interpreter"] += 1
                large.append((0, f"{name}: {line}", number))
        wrong = work / "wrong.ir"
        wrong.write_text(re.sub(r"(\$[0-9a-f]+)!", r"\1", text, count=1))
        for segment in SEGMENTS:
            here = work / f"{segment:x}"
            reference = driver_loop(args, here, loaded, segment)
            if reference is None:
                count["loads the driver loop cannot finish"] += 1
                failures.append(f"{name} {segment:x}: driver loop did not finish")
                continue
            count["loop IR compared"] += 1
            if not text or filled(args, marked, segment, work / "filled.ir") != reference["final"][1]:
                failures.append(f"{name} {segment:x}: filled IR differs from the loop IR")
            if segment != SEGMENT and re.search(r"\$[0-9a-f]+!", text):
                count["wrong marks tried"] += 1
                changed = filled(args, wrong, segment, work / "wrongly.ir")
                if changed is None:
                    failures.append(f"{name} {segment:x}: removed-mark control failed to load")
                elif changed == reference["final"][1]:
                    failures.append(f"{name} {segment:x}: a removed mark was not noticed")
                else:
                    count["wrong marks caught"] += 1
            if segment == SEGMENTS[1]:
                count["emitted C trees compared"] += 1
                if emitted(args, marked, segment, work / "emit") != [(here / "code" / f).read_bytes() for f in FILES]:
                    failures.append(f"{name} {segment:x}: qgen-emit output differs")
            if reference["blocks"] > 1024 and segment == SEGMENT:
                large.append((reference["blocks"], name, number))
            for label in ("entries", "final"):
                rows, expected = reference[label]
                starts = work / "starts"
                starts.write_text("".join(f"{k} {(s - segment) & 65535:x} {o:x}\n" for k, s, o in rows))
                given = work / "given.ir"
                done = run([args.qgen, cle, "--starts", starts, "-o", given])
                count["given start IR compared"] += 1
                if done.returncode or filled(args, given, segment, work / "filled.ir") != expected:
                    failures.append(f"{name} {segment:x}: IR with {label} starts differs, exit {done.returncode}")
        good = cle.read_bytes()

        def flipped(at):
            return good[:at] + bytes([good[at] ^ 1]) + good[at + 1 :]

        bad = [good[:20], good[:-1], good + b"\0", flipped(0), flipped(len(good) // 2), flipped(len(good) - 1), data, b""]
        for index, damaged in enumerate(bad):
            path, out = work / "bad.cle", work / "bad.ir"
            path.write_bytes(damaged)
            done = run([args.qgen, path, "-o", out])
            count["damaged or non-CLE inputs"] += 1
            if done.returncode != 1 or out.exists():
                failures.append(f"{name}: damaged input {index} not rejected")
    return count, failures, large


def main():
    parser = argparse.ArgumentParser(description="Check CLE files, the start loop of qgen and the load-address marks")
    parser.add_argument("--clets", required=True, type=Path)
    parser.add_argument("--frinc", required=True, type=Path)
    parser.add_argument("--qgen", required=True, type=Path)
    parser.add_argument("--bios", required=True, type=Path)
    parser.add_argument("--lisa", required=True, type=Path)
    parser.add_argument("--emit", required=True, type=Path, help="qgen-emit program")
    parser.add_argument("--accepted", type=Path, help="required program names relative to software/")
    parser.add_argument("--damage", type=Path, help="cle-damage program to run on every CLE file")
    parser.add_argument("--out", type=Path, default=ROOT / "firmware/build/check-qgen")
    parser.add_argument("inputs", nargs="+", type=Path)
    args = parser.parse_args()
    for key in ("clets", "frinc", "qgen", "bios", "lisa", "emit", "damage", "out"):
        if getattr(args, key):
            setattr(args, key, getattr(args, key).resolve())
    shutil.rmtree(args.out, ignore_errors=True)
    (args.out / "cle").mkdir(parents=True)

    items = []
    for name, suffix, data in gather([p.resolve() for p in args.inputs]):
        items.append((len(items), name, suffix, data))
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "container"
            path.write_bytes(data)
            for line in run([args.frinc, "members", path], check=True).stdout.splitlines():
                offset, size = map(int, line.split()[:2])
                items.append((len(items), f"{name}@{offset}", ".exe", data[offset : offset + size]))

    count, failures, large = collections.Counter(), [], []
    with ProcessPoolExecutor(os.cpu_count()) as pool:
        for more, bad, big in pool.map(partial(check, args), items):
            count += more
            failures += bad
            large += big
    with tempfile.TemporaryDirectory(dir=args.out) as folder:
        more, bad = fallback(args, Path(folder))
        count += more
        failures += bad
        more, bad = plain_far(args, Path(folder))
        count += more
        failures += bad
        more, bad = guards(args, Path(folder))
    count += more
    failures += bad
    print(f"{len(items):8} inputs")
    print(f"{len({data for _, _, _, data in items}):8} distinct inputs")
    readable = {int(p.stem) for p in (args.out / "cle").glob("*.cle")}
    print(f"{len({items[n][3] for n in readable}):8} distinct programs")
    print(f"{len({p.read_bytes() for p in (args.out / 'cle').glob('*.cle')}):8} distinct CLE files")
    if args.accepted:
        names = [name.removeprefix(str(ROOT / "software") + "/") for _, name, _, _ in items]
        inventory = collections.Counter(name.split("/")[0] for name in names if not name.endswith("/.DS_Store"))
        media = runpy.run_path(str(HERE / "check-corpus.py"))["table"]("Translation media")
        for directory, (minimum, _) in media.items():
            if inventory[directory] < int(minimum):
                failures.append(f"{directory}: only {inventory[directory]} of {minimum} required inputs")
        expected = set(args.accepted.read_text().splitlines())
        actual = {names[n] for n in readable}
        failures.extend(f"missing accepted program {name}" for name in sorted(expected - actual))
        failures.extend(f"unreviewed accepted program {name}" for name in sorted(actual - expected))
        for label, per_program in (("tier 0 identities", 1), ("loop IR compared", len(SEGMENTS)),
                                   ("given start IR compared", 2 * len(SEGMENTS)), ("emitted C trees compared", 1),
                                   ("damaged or non-CLE inputs", 8)):
            if count[label] != len(expected) * per_program:
                failures.append(f"incomplete {label}: {count[label]} of {len(expected) * per_program}")
    for key, value in sorted(count.items()):
        print(f"{value:8} {key}")
    for _, line, _ in [x for x in large if not x[0]]:
        print("         " + line.removeprefix(str(ROOT) + "/"))
    large = [x for x in large if x[0]]
    print(f"{len(large):8} programs above 1,024 blocks")
    for blocks, name, _ in sorted(large, reverse=True):
        print(f"         {blocks} blocks {name.removeprefix(str(ROOT) + '/')}")

    if large:
        blocks, name, number = max(large)
        _, _, suffix, data = items[number]
        with tempfile.TemporaryDirectory(dir=args.out) as folder:
            work = Path(folder)
            loaded = layout(args, data, suffix, work)
            start = time.monotonic()
            reference = driver_loop(args, work / "loop", loaded, SEGMENT)
            old = time.monotonic() - start
            start = time.monotonic()
            run([args.qgen, args.out / "cle" / f"{number}.cle", "-o", work / "one.ir"], check=True)
            new = time.monotonic() - start
            if not reference or filled(args, work / "one.ir", SEGMENT, work / "filled.ir") != reference["final"][1]:
                failures.append(f"{name}: timed translation differs")
        print(f"largest program {name}, {blocks} blocks: driver loop {old:.2f} s, one qgen run {new:.2f} s, {blocks/new:.0f} blocks/s")

    if args.damage:
        done = run([args.damage, *sorted((args.out / "cle").glob("*.cle"))])
        print(done.stdout.decode().rstrip())
        if done.returncode:
            failures.append("cle-damage accepted a damaged file")
    for failure in failures[:20]:
        print("FAIL", failure[:300])
    print(f"{len(failures)} failures")
    return bool(failures) or not count["programs"]


if __name__ == "__main__":
    sys.exit(main())
