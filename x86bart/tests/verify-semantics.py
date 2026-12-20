import runpy
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from types import SimpleNamespace

tests = Path(__file__).resolve().parent
runtime = tests.parent / "runtime"
build = Path(sys.argv[1]).resolve()
qemu = build / "_deps/qemu-src"
checks = runpy.run_path(str(tests / "check-qgen.py"))
mz = checks["program"]
far = bytes.fromhex("7405 ea07000000 f4 0000")
fixtures = {
    "mov.exe": mz(bytes.fromhex("31c0 b80500 50 f4"), 3),
    "wrap.exe": mz(bytes.fromhex("b80030 50 f4"), 1),
    "plain.exe": mz(bytes.fromhex("7405 ea07000020 f4 0000"), 8),
    "far.exe": mz(far, 5),
    "sub.com": bytes.fromhex("29d8 ffe2"),
    "es.com": bytes.fromhex("26a01000 b90100 ba0200 be0300 bf0400 bd0500 bb00b8 01c9 8ec3 26a21000 c3"),
}


def run(*cmd):
    result = subprocess.run(cmd, check=False, timeout=30)
    if result.returncode:
        raise SystemExit(f"Exit {result.returncode} running {' '.join(map(str, cmd))}")


def compare(name):
    count, errors, _ = checks["check"](args, (name, name, Path(name).suffix, fixtures[name]))
    if errors or not count["programs"]:
        raise SystemExit("\n".join(errors) or f"{name} rejected by both loaders")


def translate(name, data, starts=None):
    source = work / name
    source.write_bytes(data)
    cle = source.with_suffix(".cle")
    marked = source.with_suffix(".ir")
    run(args.clets, source, "-o", cle)
    options = []
    if starts:
        (work / "starts").write_text(starts)
        options = ["--starts", work / "starts"]
    run(args.qgen, cle, *options, "-o", marked)
    return marked


def sites(ir, segment, expected, end):
    found = []
    code = False
    for line in ir.read_text().splitlines():
        words = line.split()
        if words[0] == "block":
            code = words[2] == "code" and int(words[1], 16) >> 16 == segment
        if code and words[0] == "insn" and int(words[1], 16) < end:
            found.append(int(words[1], 16))
    if sorted(found) != expected:
        actual = [hex(offset) for offset in sorted(found)]
        raise SystemExit(f"{ir.name} at {segment:x} translated offsets {actual}, expected {list(map(hex, expected))}")


def discovery():
    for name, code, offsets in (("call.com", "e80300 40 ffe2 c3", {0x100, 0x103, 0x106}),
                                ("int.com", "cd21 b83412 c3", {0x102})):
        ir = translate(name, bytes.fromhex(code))
        native = {int(row[1], 16) for row in map(str.split, ir.read_text().splitlines())
                  if row[:1] == ["block"] and row[2] == "code"}
        for ip in sorted(offsets):
            if 0x20000000 + ip not in native:
                raise SystemExit(f"{name} missing native block 2000:{ip:04x}")
    roots = translate("roots.com", b"\xc3" * 3, "proc 0 100\nentry 0 102\n")
    sites(roots, 0x2000, [0x100, 0x102], 0x103)
    marked = translate("far.exe", fixtures["far.exe"])
    low = work / "far-low.ir"
    run(args.lisa, marked, low, "--tier", "0", "--base", "0x1000")
    sites(low, 0x1000, [0, 2], 7)
    reference = checks["driver_loop"](args, work / "low", (far, 0, [(0, 0)], [5]), 0x1000)
    if reference is None:
        raise SystemExit("far.exe at 1000 failed direct translation")
    if low.read_bytes() != reference["final"][1]:
        raise SystemExit("far.exe at 1000 differs from direct translation of the relocated image")


def execute(source, data, base="0x2000", starts=None):
    name = Path(source).stem
    folder = work / name
    folder.mkdir()
    marked = translate(source, data, starts)
    if name == "driver":
        roots = subprocess.check_output([args.frinc, "driver", work / source], timeout=30)
        entries = checks["described"](marked.with_suffix(".cle").read_bytes())[3]
        if [int(v, 16) for v in roots.split()] != [10, 271] or entries != [(0, 10), (0, 271)]:
            raise SystemExit(f"Expected driver offsets 000a,010f. FRINC {roots!r}, CLE {entries}")
    filled = folder / "filled.ir"
    run(args.lisa, marked, filled, "--tier", "0", "--base", base)
    run(args.emit, filled, folder)
    sources = [folder / "aot_gen0.c", tests / "verify-semantics.c"]
    if name == "driver":
        sources = [tests / "verify-dispatch.c", *sorted(folder.glob("aot_gen*.c"))]
    if name == "sub":
        sources.append(runtime / "aot_rt.c")
    run("cc", "-O2", "-I", runtime, "-I", folder, "-DCASE_" + name.upper(),
        *sources, "-o", folder / "check")
    run(folder / "check")


with tempfile.TemporaryDirectory(dir=build) as temp:
    work = Path(temp)
    (work / "cle").mkdir()
    args = SimpleNamespace(out=work, clets=build / "frinc/cle/clets", frinc=build / "frinc/frinc",
                           qgen=qemu / "build/qgen", emit=qemu / "build/qgen-emit",
                           bios=qemu / "pc-bios", lisa=build / "lisa/lisa")
    discovery()
    for control in ("plain_far", "fallback"):
        _, failures = checks[control](args, work)
        if failures:
            raise SystemExit("\n".join(failures))
    with ThreadPoolExecutor(max_workers=len(fixtures)) as pool:
        list(pool.map(compare, fixtures))
    driver = bytes.fromhex("ffffffff 0000 0a00 0f01 be8100 ffe2") + bytes(256) + bytes.fromhex("be8200 ffe2 eb00 eb00 ebfc")
    execute("driver.sys", driver, starts="proc 0 a\nentry 0 10f\nproc 0 114\n")
    execute("sub.com", fixtures["sub.com"])
    execute("rep.com", bytes.fromhex("f3a4 ffe2"))
    execute("movsw.com", bytes.fromhex("f3a5 ffe2"))
    execute("movsd.com", bytes.fromhex("f366a5 ffe2"))
    execute("sar.com", bytes.fromhex("66d1f8 ffe2"))
    execute("es.com", fixtures["es.com"])
    execute("wrap.exe", fixtures["wrap.exe"], "0xf000")
    print("QGen, fallback, relocation, starts, CALL/INT continuations, driver dispatch, loop reentry, SUB, "
          "MOVSB restart, REP byte/word/dword guards, SAR, ES and PUSH passed")
