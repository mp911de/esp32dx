import argparse
import collections
import json
import re
import runpy
import shlex
import shutil
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
MODULES = HERE.parent / "modules"


def instrument(args):
    t = args.output.resolve()
    t.mkdir()
    for name in ("tiny", "runtime"):
        shutil.copytree(args.prepared / name, t / name)
    if not (t / "runtime/catalog.h").exists():
        shutil.copyfile(MODULES / "catalog.h", t / "runtime/catalog.h")
    code_segment = runpy.run_path(str(HERE.parent / "tools/win16.py"))["code_segment"]
    ne, fix = code_segment(args.user.read_bytes(), args.segment)
    d = args.kernel.read_bytes()
    length = 3 + struct.unpack_from("<h", d, 1)[0]
    origin = struct.unpack_from("<H", d, 3)[0]
    copy = re.search(rb"\x33\xff\xb9(..)\xf3\xa4", d[length : length + 128], re.DOTALL)
    if not copy or not 0 < length < len(d) or origin + length > 65536:
        raise ValueError("unsupported MSDOS.SYS resident layout")
    hint = int.from_bytes(copy[1], "little")
    if hint + 32 > length:
        raise ValueError("DOS witness exceeds resident extent")
    anchors = []
    for i in range(3):
        pos = next(
            p
            for p in range(i * len(ne) // 3, (i + 1) * len(ne) // 3 - 16)
            if fix.isdisjoint(range(p, p + 16)) and len(set(ne[p : p + 16])) >= 11
        )
        anchors.append(pos)

    def array(data):
        return "{" + ",".join(map(str, data)) + "}"

    def change(p, a, b):
        s = p.read_text()
        if s.count(a) != 1:
            raise ValueError(f"{p}: expected one hook site {a!r}")
        p.write_text(s.replace(a, b))

    clients = []
    ips = [int(args.read_site[1], 0), int(args.find_site[1], 0)]
    for i, ip in enumerate(ips, 1):
        raw = Path((args.read_site, args.find_site)[i - 1][0]).read_bytes()
        if raw[:2] != b"MZ" or not 0 <= ip <= 65533:
            raise ValueError("invalid MZ client or IP")
        header = struct.unpack_from("<H", raw, 8)[0] * 16
        clients.append(raw[header : header + ip + 2])
        if len(clients[-1]) != ip + 2 or clients[-1][-2:] != b"\xcd\x21":
            raise ValueError("expected INT 21h at client IP")
    decl = f"""#define COV_WINDOWS_LIMIT {args.limit}
#define COV_WINDOWS_SEGMENT {args.segment}
static const unsigned cov_origin={origin},cov_kernel_size={length},cov_kernel_key_ip={origin + hint},cov_user_size={len(ne)};
static const unsigned cov_client_ip[2]={array(ips)},cov_client_ah[2]={{0x3f,0x4e}};
static const u8 cov_client[2][{max(map(len, clients))}]={{{",".join(array(v) for v in clients)}}};
static const u8 cov_kernel_key[32]={array(d[hint : hint + 32])};
static const unsigned cov_user_offset[3]={array(anchors)};
static const u8 cov_user_key[3][16]={{{",".join(array(ne[p : p + 16]) for p in anchors)}}};
"""
    header = t / "tiny/proof.h"
    header.write_text(decl + (HERE / "coverage-probe.h").read_text())
    i = t / "tiny/i386.c"
    f = t / "tiny/fast/fast.h"
    c = t / "runtime/catalog.h"
    change(
        i,
        "noinline void IRAM_ATTR try_jcc8(CPUI386 *cpu)",
        '#include "proof.h"\nnoinline void IRAM_ATTR try_jcc8(CPUI386 *cpu)',
    )
    change(
        i,
        "if ((cpu->cc.dst == 0) ^ (op & 1)) {",
        """if ((cpu->cc.dst == 0) ^ (op & 1)) {
                    if (cov_service || (cov_windows && cpu->cpl == 3 && cov_win_count < COV_WINDOWS_LIMIT))
                        cov_event(cpu,cpu->next_ip,op,'I',-1);""",
    )
    change(
        i,
        "static bool IRAM_ATTR_CPU_EXEC1 cpu_exec1(CPUI386 *cpu, int stepcount, unsigned long deadline)",
        """static bool IRAM_ATTR_CPU_EXEC1 proof_raw(CPUI386 *cpu, int stepcount, unsigned long deadline)""",
    )
    change(
        i,
        "cpu->ip = cpu->next_ip;\n\tTRY(fetch8pf(cpu, &b1));",
        """cpu->ip = cpu->next_ip;
        cov_last[1]=0;
        TRY(fetch8pf(cpu, &b1));
        if (cov_service || b1 == 0xcd || (cov_windows && cpu->cpl == 3 && cov_win_count < COV_WINDOWS_LIMIT))
            cov_event(cpu,cpu->ip,b1,'I',1);""",
    )
    change(
        i,
        "enum { TS_JMP, TS_CALL, TS_INT, TS_IRET };",
        """static bool cpu_exec1(CPUI386 *cpu,int stepcount,unsigned long deadline) {
        cov_last[1]=0;
        bool ok=proof_raw(cpu,stepcount,deadline);
        if (!ok) cov_cancel(1,'f');
        return ok;
    }
    enum { TS_JMP, TS_CALL, TS_INT, TS_IRET };""",
    )
    change(
        f,
        "#define DISPATCH do { ins = pc;",
        r"""#define DISPATCH do { cov_last[0]=0; ins = pc;""",
    )
    change(
        f,
        "insns_interp++; OP_CLK(op_clocks[*pc]);",
        r"""insns_interp++; \
     if(cov_service || *pc==0xcd || (cov_windows && cpu->cpl==3 && cov_win_count<COV_WINDOWS_LIMIT)) { \
        int own=cov_event(cpu,EIP_OF(pc),*pc,'F',0); if (cov_reference && own) goto slow; \
     } OP_CLK(op_clocks[*pc]);""",
    )
    change(
        f,
        "slow:\t/* the current instruction",
        "slow:\tcov_cancel(0,'s'); /* the current instruction",
    )
    change(f, "fault:\t/* an exception", "fault:\tcov_cancel(0,'f'); /* an exception")
    change(
        f,
        "if (unlikely(action == 2)) { insns_interp--;",
        "if (unlikely(action == 2)) { cov_cancel(0,'h'); insns_interp--;",
    )
    change(
        c,
        "static void bart_commit_site(unsigned kind, CPUI386 *cpu, u32 ip) {",
        "static void bart_commit_site(unsigned kind, CPUI386 *cpu, u32 ip) {\n    cov_native(kind,cpu,ip);",
    )
    runtime = t / "runtime/aot_run.h"
    delivered = "bool ok = kernel_interrupt(cpu,ret & 255u);"
    if delivered in runtime.read_text():
        change(
            runtime,
            delivered,
            "cov_last[1]=0; if (cov_service) cov_event(cpu,entry_ip,0xcd,'N',1); "
            + delivered
            + " if (!ok) cov_cancel(1,'f');",
        )
    mac = args.mac.resolve()
    rows = json.loads((mac / "compile_commands.json").read_text())
    row = next(row for row in rows if row["file"].endswith("tiny386-src/fast/fast.c"))
    cc = shlex.split(
        row["command"].replace(str(mac / "_deps/tiny386-src"), str(t / "tiny"))
    )
    obj = t / "fast.c.o"
    subprocess.run(
        [
            *cc[: cc.index("-o")],
            "-I" + str(t / "runtime"),
            "-I" + str(MODULES),
            f'-DBART_LE_VERIFIER="{MODULES / "p4/le_verify.py"}"',
            "-DAOT_KEEP_CHECK",
            "-DAOT_V86",
            "-DNATIVE_PROGRAMS",
            "-DAOT_COUNT",
            "-UAOT_VERIFY",
            "-std=gnu17",
            "-w",
            "-UI386_TIMING",
            "-o",
            obj,
            "-c",
            t / "tiny/fast/fast.c",
        ],
        cwd=mac,
        check=True,
    )
    lib = t / "libmachine.a"
    shutil.copyfile(args.prepared / "libmachine.a", lib)
    subprocess.run(["ar", "rcs", lib, obj], check=True)
    cmd = subprocess.check_output(
        [args.ninja, "-t", "commands", "esp386dx-native"], cwd=mac, text=True
    ).splitlines()[-1]
    link = shlex.split(cmd.split(" && ")[1])
    link[link.index("-o") + 1] = str(t / "oracle")
    link[link.index("native/libtiny386_fast.a")] = str(lib)
    idx = link.index("native/libinput.a")
    link[idx : idx + 1] = [
        r["command"].split(" -o ")[1].split()[0]
        for r in rows
        if "CMakeFiles/input.dir/" in r["command"]
    ]
    link = [
        str(args.prepared.resolve() / Path(a).name) if a.endswith(".c.o") else a
        for a in link
    ]
    subprocess.run([*link, "-Wl,-export_dynamic"], cwd=mac, check=True)
    print(t / "oracle")


def read(path, side):
    rows = {}
    bounds = []
    active = None
    sequence = 0
    complete = False
    with path.open() as stream:
        header = stream.readline().split()
        if (
            len(header) != 5
            or header[:2] != ["BEGIN", side]
            or header[2] not in ("windows", "dos")
        ):
            raise ValueError(f"{path}: expected {side} trace")
        for lineno, line in enumerate(stream, 2):
            t = line.split()
            if complete or not t:
                raise ValueError(f"{path}:{lineno}: unexpected record")
            if t[0] == "I" and len(t) == 11:
                _, ident, owner, cs, ip, linear, cpl, vm, pg, engine, data = t
                sequence += 1
                if (
                    int(ident) != sequence
                    or engine not in ("F", "I", "N")
                    or not 1 <= len(bytes.fromhex(data)) <= 15
                ):
                    raise ValueError(f"{path}:{lineno}: invalid instruction")
                if owner != "3" and (active is None or owner != active[0]):
                    raise ValueError(f"{path}:{lineno}: instruction outside service")
                rows[ident] = ((owner, cs, ip, linear, cpl, vm, pg, data), engine)
            elif t[0] == "X" and len(t) == 3 and t[2] in ("s", "f", "h"):
                if rows.pop(t[1])[1] == "N":
                    raise ValueError(
                        f"{path}:{lineno}: committed instruction cancelled"
                    )
            elif t[0] == "N" and len(t) == 2 and rows[t[1]][1] == "F":
                rows[t[1]] = (rows[t[1]][0], "N")
            elif t[0] == "HMA" and len(t) == 4:
                bounds.append(t)
            elif t[0] == "SERVICE" and len(t) == 3 and active is None:
                active = t[1:]
                bounds.append(t)
            elif t[0] == "ENDSERVICE" and len(t) == 5 and active and t[1] == active[0]:
                cs, ip = active[1].split(":")
                if t[2] != f"{cs}:{int(ip, 16) + 2:04x}":
                    raise ValueError(f"{path}:{lineno}: wrong return address")
                active = None
                bounds.append(t)
            elif t[0] == "END" and len(t) == 3 and int(t[1]) == sequence and not active:
                if int(t[2]) != sum(site[0] == "3" for site, _ in rows.values()):
                    raise ValueError(f"{path}:{lineno}: mismatched window extent")
                complete = True
            else:
                raise ValueError(f"{path}:{lineno}: invalid event {line.rstrip()}")
    if (
        not complete
        or not rows
        or (side == "x86" and any(engine != "I" for _, engine in rows.values()))
    ):
        raise ValueError(f"{path}: incomplete or non-reference execution")
    scope, segment, limit = header[2], int(header[3]), int(header[4])
    owners = {s[0] for s, _ in rows.values()}
    if scope == "windows":
        if bounds or owners != {"3"} or len(rows) != limit:
            raise ValueError(f"{path}: expected {limit} Windows instructions")
    elif owners != {"1", "2"} or [(b[0], b[1]) for b in bounds] != [
        (event, owner)
        for owner in ("1", "2")
        for event in ("HMA", "SERVICE", "ENDSERVICE")
    ]:
        raise ValueError(f"{path}: expected complete read and find calls")
    return (scope, segment, limit, bounds), list(rows.values())


def decode(ip, data):
    lines = (
        subprocess.check_output(
            ["ndisasm", "-b", "16", "-o", str(int(ip, 16)), "-"],
            input=bytes.fromhex(data),
        )
        .decode()
        .splitlines()
    )
    return lines[0].split(None, 2)[2]


def compare(args):
    bounds, reference = read(args.reference, "x86")
    markers, trial = read(args.native, "native")
    if bounds != markers:
        raise ValueError("service boundaries, image extent, or AX/CF results differ")
    if len(reference) != len(trial):
        raise ValueError(
            f"instruction totals differ: x86 {len(reference)}, trial {len(trial)}"
        )
    labels = {"1": "DOS read", "2": "DOS find", "3": f"USER.EXE segment {bounds[1]}"}
    for index, ((left, _), (right, _)) in enumerate(
        zip(reference, trial, strict=True), 1
    ):
        if left != right:
            raise ValueError(
                f"first differing instruction {index}: x86 {left}, native {right}"
            )
    for owner in sorted({s[0] for s, _ in reference}):
        rows = [(s, e) for s, e in trial if s[0] == owner]
        native = sum(e == "N" for _, e in rows)
        print(
            f"{labels[owner]}: {native}/{len(rows)} ({100 * native / len(rows):.2f}%)"
        )
        first = next(((i, s) for i, (s, e) in enumerate(rows, 1) if e != "N"), None)
        if first:
            i, (_, cs, ip, linear, cpl, vm, pg, data) = first
            print(
                f"  first fallback #{i} {cs}:{ip} linear={linear} cpl={cpl} vm={vm} pg={pg} {decode(ip, data)}"
            )
        if args.hot:
            counts = collections.Counter(
                (s[1], s[2], s[7]) for s, e in rows if e != "N"
            )
            for (cs, ip, data), n in counts.most_common(args.hot):
                print(f"  {n:5} {cs}:{ip} {decode(ip, data)}")


def main():
    parser = argparse.ArgumentParser(
        description="Build a host-only instruction coverage probe and compare paired x86 and native traces."
    )
    actions = parser.add_subparsers(dest="action", required=True)
    b = actions.add_parser(
        "build", help="instrument a private copy of a prepared Mac module build"
    )
    for option in ("prepared", "mac", "output", "kernel", "user"):
        b.add_argument("--" + option, type=Path, required=True)
    b.add_argument("--segment", type=int, default=1)
    b.add_argument(
        "--limit",
        type=int,
        default=4096,
        help="number of identified Windows instructions",
    )
    b.add_argument("--ninja", default="ninja")
    for name in ("read", "find"):
        b.add_argument(
            "--" + name + "-site", nargs=2, metavar=("CLIENT.EXE", "IP"), required=True
        )
    c = actions.add_parser(
        "compare",
        help="require equal boundaries and identical ordered fetched instructions",
    )
    c.add_argument("reference", type=Path)
    c.add_argument("native", type=Path)
    c.add_argument(
        "--hot", type=int, default=0, help="number of most frequent fallback sites"
    )
    args = parser.parse_args()
    if args.action == "build":
        if not 0 < args.limit <= 0xFFFFFFFF:
            parser.error("--limit must fit a positive 32-bit count")
        instrument(args)
    else:
        compare(args)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
