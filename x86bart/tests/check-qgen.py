import argparse
import collections
import enum
import hashlib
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
import threading
import zlib
from concurrent.futures import ProcessPoolExecutor
from multiprocessing import get_context
from pathlib import Path

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
gather = runpy.run_path(str(HERE / "check-cle.py"), run_name="gather")["gather"]
SEGMENT = 0x2000
local = threading.local()
LOAD_OPTION_SETS = ([], ["--short-final-page"], ["--dos-primary"], ["--short-final-page", "--dos-primary"])
STATUS_PREFIX = "= "
ServerState = enum.Enum("ServerState", "NOT_STARTED SERVING DEAD")
Reading = enum.Enum("Reading", "ACCEPTED REJECTED_BY_CLETS REJECTED_BY_FRINC REJECTED_BY_BOTH")


def run_allowing_exit_1(command, **options):
    done = subprocess.run([str(c) for c in command], capture_output=True, timeout=600, close_fds=False, **options)
    if done.returncode not in (0, 1):
        raise RuntimeError(f"{command}: exit {done.returncode}, {done.stderr[-300:]!r}")
    return done


class Server:
    def __init__(self, tool):
        self.tool = tool
        self.state = ServerState.NOT_STARTED

    def run(self, command):
        if self.state is ServerState.DEAD:
            raise RuntimeError(f"{self.tool} {command}: server is dead")
        if self.state is ServerState.NOT_STARTED:
            self.process = subprocess.Popen([self.tool, "each"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
            self.state = ServerState.SERVING
        limit = threading.Timer(600, self.process.kill)
        limit.start()
        try:
            self.process.stdin.write("\t".join(map(str, command)) + "\n")
            self.process.stdin.flush()
            lines = []
            for line in self.process.stdout:
                if line.startswith(STATUS_PREFIX):
                    status = int(line[len(STATUS_PREFIX):])
                    if status not in (0, 1):
                        raise RuntimeError(f"{self.tool} {command}: exit {status}")
                    return status, lines
                lines.append(line)
        except BrokenPipeError:
            self.state = ServerState.DEAD
            raise
        finally:
            limit.cancel()
        self.state = ServerState.DEAD
        raise RuntimeError(f"{self.tool} {command}: exit {self.process.wait()}")


def run_in_server(tool, *command):
    return local.__dict__.setdefault(tool, Server(tool)).run(command)


def load_with_frinc(args, data, suffix, work):
    path = work / f"program{suffix}"
    path.write_bytes(data)
    status, lines = run_in_server(args.frinc, "driver", path)
    if not status:
        roots = [int(x, 16) for x in lines[0].split()]
        return bytearray(data), 0, list(dict.fromkeys((0, r) for r in roots)), []
    for options in LOAD_OPTION_SETS:
        image, table = work / "image", work / "table"
        if run_in_server(args.frinc, "load", path, image, table, *options)[0]:
            continue
        lines = [line.split() for line in table.read_text().splitlines()]
        origin = int(lines[0][1], 16) - SEGMENT * 16
        loaded = bytearray(image.read_bytes())
        entries = [((int(lines[1][1], 16) - SEGMENT) & 65535, int(lines[1][2], 16))]
        fixups = [int(line[0], 16) for line in lines[2:]]
        if data[:2] == b"MZ":
            path = work / "inner"
            path.write_bytes(loaded)
            status, lines = run_in_server(args.frinc, "driver", "--mz", path)
            if not status:
                entries += [(0, int(x, 16)) for x in lines[0].split()]
        for at in fixups:
            word = struct.unpack_from("<H", loaded, at)[0]
            struct.pack_into("<H", loaded, at, (word - SEGMENT) & 65535)
        return loaded, origin, list(dict.fromkeys(entries)), fixups
    return None


def parse_cle(cle):
    origin, size, nfixup, nentry = struct.unpack_from("<4I", cle)
    at = 16 + size
    fixups = list(struct.unpack_from(f"<{nfixup}I", cle, at))
    entries = [(s, o) for o, s in struct.iter_unpack("<HH", cle[at + 4 * nfixup : -8])]
    good = zlib.crc32(cle[:-4]) == struct.unpack("<I", cle[-4:])[0] and nentry == len(entries)
    return good, bytearray(cle[16:at]), origin, entries, fixups


def ne_offset(data):
    at = struct.unpack_from("<I", data, 60)[0] if data[:2] == b"MZ" and len(data) >= 64 else len(data)
    return at if data[at : at + 2] == b"NE" else 0


def ne_segments(data, ne):
    count, table = (struct.unpack_from("<H", data, ne + at)[0] for at in (28, 34))
    return [struct.unpack_from("<3H", data, ne + table + 8 * index) for index in range(count)]


def segments_match(cle, data, ne):
    segments, shift = ne_segments(data, ne), struct.unpack_from("<H", data, ne + 50)[0]
    count = len(segments)
    if struct.unpack_from("<I", cle)[0] != 0x80000000 | count or zlib.crc32(cle[:-4]) != struct.unpack("<I", cle[-4:])[0]:
        return False
    at = 16 + 4 * count
    for (sector, length, flags), size in zip(segments, struct.unpack_from(f"<{count}I", cle, 16)):
        start = sector << shift
        expected = 0 if flags & 1 else length or 65536
        if size != expected or cle[at : at + size] != data[start : start + size]:
            return False
        at += size
    return True


def mz_program(code, fixup):
    header = struct.pack("<2s13H", b"MZ", (32 + len(code)) % 512, 1, 1, 2, 0, 0xFFFF, 0, 0x100, 0, 0, 0, 28, 0)
    return header + struct.pack("<HH", fixup, 0) + code


def check_relocation_exits(args, work):
    count, failures = collections.Counter(), []
    cases = (
        ("xor ax,ax / mov ax,SEG", "31c0b8050050f4", 3, 0),
        ("xor eax,eax / mov ax,SEG", "6631c0b8050050f4", 4, 1),
        ("xor eax,eax / mov eax,SEG", "6631c066b80500000050f4", 5, 1),
        ("mov ax,SEG that wraps", "b8003050f4", 1, 0),
    )
    for index, (name, code, at, exits) in enumerate(cases):
        folder = work / f"case{index}"
        folder.mkdir()
        data = mz_program(bytes.fromhex(code), at)
        (folder / "program.exe").write_bytes(data)
        cle, marked = folder / "program.cle", folder / "marked.ir"
        run_allowing_exit_1([args.clets, folder / "program.exe", "-o", cle])
        done = run_allowing_exit_1([args.qgen, cle, "-o", marked])
        count["fallback programs"] += 1
        if done.returncode:
            failures.append(f"{name}: qgen exit {done.returncode} {done.stderr.decode()[-200:]}")
            continue
        text = marked.read_text()
        if f"\nreloc_exits {exits}\n" not in text:
            failures.append(f"{name}: expected {exits} reloc_exits")
        if exits:
            count["fallback programs sent to the interpreter"] += 1
            if re.search(r"\$[0-9a-f]*005\b", text):
                failures.append(f"{name}: a segment value is in the IR without a mark")
    return count, failures


def check_plain_far_target(args, work):
    folder = work / "far"
    folder.mkdir()
    (folder / "program.exe").write_bytes(mz_program(bytes.fromhex("7405ea07000020f40000"), 8))
    cle, marked = folder / "program.cle", folder / "marked.ir"
    run_allowing_exit_1([args.clets, folder / "program.exe", "-o", cle])
    count, failures = collections.Counter({"plain far target programs": 1}), []
    done = run_allowing_exit_1([args.qgen, cle, "-o", marked])
    (folder / "code").mkdir()
    if done.returncode or run_allowing_exit_1([args.emit, marked, folder / "code"]).returncode:
        return count, ["plain far target: not translated"]
    code = "".join((folder / "code" / f"aot_gen{i}.c").read_text() for i in range(16))
    if "L20000007:" not in code:
        failures.append("plain far target: no block at the offset the case needs")
    if not re.search(r"cs_base = 0x20000u;\s+eip = 0x7u;\s+JUMP_OUT\(0x7\);", code):
        failures.append("plain far target: the C links to the block at the build address")
    return count, failures


def com_image(*parts):
    image = bytearray(0xFF00)
    for offset, code in parts:
        image[offset - 0x100 : offset - 0x100 + len(code)] = code
    return bytes(image)


def translated(args, folder, data, suffix):
    folder.mkdir()
    source, cle, marked = folder / f"program{suffix}", folder / "program.cle", folder / "marked.ir"
    source.write_bytes(data)
    run_allowing_exit_1([args.clets, source, "-o", cle], check=True)
    run_allowing_exit_1([args.qgen, cle, "-o", marked], check=True)
    return cle, marked


def limit_file_size():
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (64, 64))


def check_edge_cases(args, work):
    count, failures = collections.Counter(), []
    for index, code in enumerate(("6766f3a5f4", "6667f3a5f4", "66f367a5f4")):
        _, marked = translated(args, work / f"prefix{index}", mz_program(bytes.fromhex(code) + bytes(8), 8), ".exe")
        count["prefix orders"] += 1
        text = marked.read_text()
        if re.findall(r"^  rep .*", text, re.M) != ["  rep 1a4 4 ds 1 0"]:
            failures.append(f"prefixes {code}: not one MOVSD with 32-bit addresses")
    wraps = (("NOP at FFFF", 0xFFFF, "90"), ("POPF at FFFF", 0xFFFF, "9d"), ("XOR across FFFF", 0xFFFE, "31c0"))
    for index, (name, at, code) in enumerate(wraps):
        data = com_image((0x100, b"\xe9" + struct.pack("<H", at - 0x103)), (at, bytes.fromhex(code)))
        _, marked = translated(args, work / f"wrap{index}", data, ".com")
        count["instructions at offset FFFF"] += 1
        for key, kind, following in re.findall(r"^block ([0-9a-f]{8}) (\S+) ([0-9a-f]{8})", marked.read_text(), re.M):
            if int(following, 16) & 0xFFFF <= int(key, 16) & 0xFFFF:
                failures.append(f"{name}: {kind} block {key} ends at {following}")

    for service in (0x81, 0x82):
        code = bytes.fromhex("80fc0177148adc32ffd1e3b4") + bytes([service]) + bytes.fromhex("cd2a2effa72001")
        data = com_image((0x100, code), (0x119, b"\xf4"), (0x120, bytes.fromhex("2401260190f490f4")))
        _, marked = translated(args, work / f"critical{service}", data, ".com")
        count["tables behind INT 2Ah"] += 1
        found = {key for key in ("20000124", "20000126") if f"block {key} " in marked.read_text()}
        if len(found) != (2 if service == 0x82 else 0):
            failures.append(f"INT 2Ah with AH {service:02x}h: {len(found)} of 2 table targets found")

    folder = work / "functions"
    folder.mkdir()
    for functions in (65535, 65536):
        blocks = "".join(f"block {n << 16:08x} interp {(n << 16) + 1:08x} 1 1 1\n  interp 0\nend\n" for n in range(functions))
        (folder / "many.ir").write_text(f"bart-ir 1\nrange 0 100000\nreloc_exits 0\n{blocks}blocks {functions}\n")
        out = folder / str(functions)
        out.mkdir()
        done = run_allowing_exit_1([args.emit, folder / "many.ir", out])
        count["function limit cases"] += 1
        if (done.returncode == 0) != (functions == 65535):
            failures.append(f"{functions} functions: qgen-emit exit {done.returncode}")

    cle, marked = translated(args, work / "publish", mz_program(bytes.fromhex("31c0" * 40 + "f4") + bytes(16), 90), ".exe")
    folder = work / "publish"
    out = folder / "junk.ir"
    for value in ("123junk", "0x10000", ""):
        done = subprocess.run([str(args.lisa), str(marked), "-o", str(out), "--tier", "0", "--base", value], capture_output=True, timeout=600)
        count["bad segments"] += 1
        if not done.returncode or out.exists():
            failures.append(f"lisa --base {value!r}: accepted")
        out.unlink(missing_ok=True)
    for name, source, command in (
        ("lisa", marked, lambda p: [args.lisa, p, "-o", p, "--tier", "0"]),
        ("qgen", cle, lambda p: [args.qgen, p, "-o", p]),
        ("clets", folder / "program.exe", lambda p: [args.clets, p, "-o", p]),
    ):
        same = folder / f"same-{name}{source.suffix}"
        original = source.read_bytes()
        same.write_bytes(original)
        done = run_allowing_exit_1(command(same), preexec_fn=limit_file_size)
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
        reading = Reading.REJECTED_BY_CLETS if run_in_server(args.clets, source, "-o", cle)[0] else Reading.ACCEPTED
        ne = ne_offset(data)
        if not ne:
            loaded = load_with_frinc(args, data, suffix, work)
            if loaded is None:
                reading = Reading.REJECTED_BY_BOTH if reading is Reading.REJECTED_BY_CLETS else Reading.REJECTED_BY_FRINC
        if ne and reading is Reading.REJECTED_BY_CLETS:
            if cle.exists():
                failures.append(f"{name}: clets left output after rejecting input")
            if any(not flags & 1 for _, _, flags in ne_segments(data, ne)):
                failures.append(f"{name}: clets rejects a Windows file with code")
            else:
                count["Windows files without code"] += 1
            return count, failures, large
        if reading is not Reading.ACCEPTED:
            if reading is not Reading.REJECTED_BY_FRINC and cle.exists():
                failures.append(f"{name}: clets left output after rejecting input")
            elif reading is not Reading.REJECTED_BY_BOTH:
                failures.append(f"{name}: clets and frinc disagree on acceptance")
                count["programs only one of clets and frinc reads"] += 1
            else:
                count["files rejected by both"] += 1
            return count, failures, large
        count["programs"] += 1
        if ne:
            if not segments_match(cle.read_bytes(), data, ne):
                failures.append(f"{name}: CLE file differs from the code segments of the program")
            count["CLE files compared with NE segments"] += 1
        else:
            good, image, origin, entries, fixups = parse_cle(cle.read_bytes())
            if not good or (image, origin, entries, fixups) != (loaded[0], loaded[1], loaded[2], sorted(loaded[3])):
                failures.append(f"{name}: CLE file differs from what frinc loads")
            count["CLE files compared with frinc"] += 1
        marked = work / "marked.ir"
        done = run_allowing_exit_1([args.qgen, cle, "-o", marked])
        text = marked.read_bytes() if not done.returncode else b""
        identity = work / "identity.ir"
        if text and run_in_server(args.lisa, marked, "-o", identity, "--tier", "0")[0]:
            again = run_allowing_exit_1([args.lisa, marked, "-o", identity, "--tier", "0"])
            return count, [f"{name}: lisa each failed, alone it gives exit {again.returncode}, {again.stderr[-200:]!r}"], large
        if not text or identity.read_bytes() != text:
            return count, [f"{name}: QGen or tier 0 identity failed, {done.stderr[-200:]!r}"], large
        count["tier 0 identities"] += 1
        instructions = re.findall(rb"^block \S+ \S+ \S+ (\d+) ", text, re.M)
        count["IR instructions"] += sum(map(int, instructions))
        count["blocks cut at a relocated value"] += int(re.search(rb"^reloc_exits (\d+)$", text, re.M)[1])
        blocks = len(instructions)
        if blocks > 1024:
            large.append((blocks, name))
    return count, failures, large


def container_and_members(args, item):
    name, _, data = item
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "container"
        path.write_bytes(data)
        status, lines = run_in_server(args.frinc, "members", path)
    if status:
        raise RuntimeError(f"{name}: frinc cannot read it")
    inner = [tuple(map(int, line.split()[:2])) for line in lines]
    return [item, *((f"{name}@{offset}", ".exe", data[offset : offset + size]) for offset, size in inner)]


def init_worker(args, containers):
    global shared
    shared = args, containers


def check_container(index):
    args, containers = shared
    found = []
    for part, (name, suffix, data) in enumerate(container_and_members(args, containers[index])):
        number = f"{index}-{part}"
        found.append((number, name, hashlib.sha256(data).digest(), *check(args, (number, name, suffix, data))))
    return found


def run_in_tempdir(args, special):
    with tempfile.TemporaryDirectory(dir=args.out) as folder:
        return special(args, Path(folder))


def main():
    parser = argparse.ArgumentParser(description="Check CLE files and the Translation IR of qgen")
    parser.add_argument("--clets", required=True, type=Path)
    parser.add_argument("--frinc", required=True, type=Path)
    parser.add_argument("--qgen", required=True, type=Path)
    parser.add_argument("--lisa", required=True, type=Path)
    parser.add_argument("--emit", required=True, type=Path, help="qgen-emit program")
    parser.add_argument("--accepted", type=Path, help="required program names relative to software/")
    parser.add_argument("--out", type=Path, default=ROOT / "firmware/build/check-qgen")
    parser.add_argument("inputs", nargs="+", type=Path)
    args = parser.parse_args()
    for key in ("clets", "frinc", "qgen", "lisa", "emit", "out"):
        if getattr(args, key):
            setattr(args, key, getattr(args, key).resolve())
    shutil.rmtree(args.out, ignore_errors=True)
    (args.out / "cle").mkdir(parents=True)

    containers = list(gather([p.resolve() for p in args.inputs]))
    order = sorted(range(len(containers)), key=lambda index: -len(containers[index][2]))
    with ProcessPoolExecutor(os.cpu_count(), get_context("fork"), init_worker, (args, containers)) as pool:
        extra = [pool.submit(run_in_tempdir, args, special) for special in (check_relocation_exits, check_plain_far_target, check_edge_cases)]
        done = dict(zip(order, pool.map(check_container, order)))
    count, failures, large, items = collections.Counter(), [], [], {}
    for index in range(len(containers)):
        for number, name, content, more, bad, big in done[index]:
            items[number] = name, content
            count += more
            failures += bad
            large += big
    for more, bad in (special.result() for special in extra):
        count += more
        failures += bad
    print(f"{len(items):8} inputs")
    print(f"{len({content for _, content in items.values()}):8} distinct inputs")
    readable = {p.stem for p in (args.out / "cle").glob("*.cle")}
    print(f"{len({items[n][1] for n in readable}):8} distinct programs")
    print(f"{len({p.read_bytes() for p in (args.out / 'cle').glob('*.cle')}):8} distinct CLE files")
    if args.accepted:
        names = {number: name.removeprefix(str(ROOT / "software") + "/") for number, (name, _) in items.items()}
        inventory = collections.Counter(name.split("/")[0] for name in names.values() if not name.endswith("/.DS_Store"))
        media = runpy.run_path(str(HERE / "check-corpus.py"))["table"]("Translation media")
        for directory, (minimum, _) in media.items():
            if inventory[directory] < int(minimum):
                failures.append(f"{directory}: only {inventory[directory]} of {minimum} required inputs")
        expected = set(args.accepted.read_text().splitlines())
        actual = {names[n] for n in readable}
        failures.extend(f"missing accepted program {name}" for name in sorted(expected - actual))
        failures.extend(f"unreviewed accepted program {name}" for name in sorted(actual - expected))
        if count["tier 0 identities"] != len(expected):
            failures.append(f"incomplete tier 0 identities: {count['tier 0 identities']} of {len(expected)}")
    for key, value in sorted(count.items()):
        print(f"{value:8} {key}")
    print(f"{len(large):8} programs above 1,024 blocks")
    for blocks, name in sorted(large, reverse=True):
        print(f"         {blocks} blocks {name.removeprefix(str(ROOT) + '/')}")

    for failure in failures[:20]:
        print("FAIL", failure[:300])
    print(f"{len(failures)} failures")
    return bool(failures) or not count["programs"]


if __name__ == "__main__":
    sys.exit(main())
