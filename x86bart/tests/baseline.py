#!/usr/bin/env python3
import argparse
import filecmp
import os
import re
import runpy
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GCC = Path.home() / ".espressif/tools/riscv32-esp-elf/esp-15.2.0_20251204/riscv32-esp-elf/bin"
PY = [sys.executable, "-B"]
FAT = runpy.run_path(str(ROOT / "firmware/native/net-fat.py"))["Fat"]
LIMIT = 280
KEEP = """
import runpy, sys, tempfile
from pathlib import Path
base = Path(sys.argv.pop(1))
class Keep:
    n = 0
    def __init__(self, *a, **k):
        Keep.n += 1
        self.name = str(base / f"temp{Keep.n:05}")
        Path(self.name).mkdir(parents=True)
    def __enter__(self):
        return self.name
    def __exit__(self, *a):
        return False
tempfile.TemporaryDirectory = Keep
tool = sys.argv[1]
sys.argv = sys.argv[1:]
sys.path.insert(0, str(Path(tool).parent))
runpy.run_path(tool, run_name="__main__")
"""


class Run:
    def __init__(self, args):
        self.out = args.out.resolve()
        self.inputs = args.inputs.resolve()
        self.captures = self.inputs / "captures"
        source = args.source.resolve()
        self.source = source
        self.tools = source / "tools"
        self.modules = source / "modules"
        self.runtime = source / "runtime"
        build = args.tools.resolve()
        self.qemu = build / "_deps/qemu-src"
        self.qgen = self.qemu / "build/qgen"
        self.frinc = build / "frinc/frinc"
        self.flags = self.inputs / "toolchain/cflags"

    def guest(self, image, name):
        target = self.out / "guest" / image / name
        volume = FAT((self.inputs / f"{image}.img").read_bytes())
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(volume.read(name))
        return target


class Job:
    def __init__(self, run, name):
        self.r = run
        self.name = name
        self.out = run.out / "out" / name
        self.work = run.out / "work" / name.replace("/", ".")
        for path in (self.out, self.work):
            path.mkdir(parents=True)
        self.lines = []

    def environment(self, extra=()):
        env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1", TMPDIR=str(self.work), LC_ALL="C",
                   FRINC=str(self.r.frinc), PATH=f"{GCC}:{os.environ['PATH']}")
        env.update({k: str(v) for k, v in dict(extra).items()})
        return env

    def clean(self, text):
        text = text.replace(str(self.work), ".").replace(str(self.r.source), "X86BART")
        return re.sub(r"tmp[a-z0-9_]{8}", "tmpX", re.sub(r"/(private/)?var/folders/[^ :'\"\n]+", "TMP", text))

    def call(self, label, command, cwd=None, **env):
        done = subprocess.run([str(c) for c in command], cwd=cwd, env=self.environment(env),
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=LIMIT, check=False)
        text = self.clean(done.stdout.decode("utf-8", "replace")).strip()
        last = text.splitlines()[-1] if text else ""
        self.lines.append(f"{label}\texit {done.returncode}\t{last}")
        return done.returncode, text

    def keep(self, folder, label=""):
        for path in sorted(folder.rglob("*")):
            if path.is_file() and path.suffix in (".c", ".h", ".inc", ".csv"):
                target = self.out / label / path.relative_to(folder)
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_text(self.clean(path.read_text(errors="replace")))

    def sizes(self, folder, label=""):
        for path in sorted(folder.rglob("*.bin")):
            if path.name in ("module.bin", "payload.bin", "bundle.bin") or re.fullmatch(r"b[0-9a-f]{0,16}\.bin", path.name):
                self.lines.append(f"size\t{label}{path.relative_to(folder)}\t{path.stat().st_size if path.is_file() else 0}")
                if not path.is_file():
                    continue
                sealed = path.name == "bundle.bin" or path.name.startswith("b")
                target = self.out / "modules" / label / path.relative_to(folder)
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(path.read_bytes()[80 if sealed else 0:])


def emitter(job, seeds, memory):
    r = job.r
    status, text = job.call("qgen", [r.qgen, "-accel", "tcg", "-M", "isapc", "-cpu", "486", "-L",
                                     r.qemu / "pc-bios", "-display", "none", "-S", "-nodefaults"],
                            AOT_MEM=r.captures / memory, AOT_LIST=r.captures / seeds, AOT_OUT=job.out)
    summary = [x for x in text.splitlines() if x.startswith("functions ")]
    if summary:
        job.lines[-1] = f"qgen\texit {status}\t{summary[-1]}"
    (job.out / "aot_image.bin").unlink(missing_ok=True)
    (job.out / "aot.ir").unlink(missing_ok=True)


def translate(job, source, *extra):
    r = job.r
    job.call("translate", [*PY, r.tools / "translate-mov.py", source, job.work / "b.bin", "--qgen", r.qgen,
                           "--bios", r.qemu / "pc-bios", "--flags", r.flags,
                           "--work", job.work / "work", *extra])
    job.keep(job.work)
    job.sizes(job.work)


def signed(job, label, tool, *args):
    job.call(label, [*PY, "-c", KEEP, job.work, job.r.tools / tool, *args])
    job.keep(job.work)
    job.sizes(job.work)


def size_module(job, generated, label):
    r = job.r
    build = job.work / f"size-{label}"
    shutil.copytree(generated, build)
    for name in ("aot_gen.h", "aot_run.h", "aot_verify.h", "aot_rt.c"):
        if not (build / name).exists():
            shutil.copy(r.runtime / name, build / name)
    flags = ["@" + str(r.flags), "-ffunction-sections", "-fdata-sections", "-fno-jump-tables",
             "-fno-tree-switch-conversion", "-std=gnu23", "-fzero-init-padding-bits=all",
             "-fno-malloc-dce", "-w", "-fno-strict-aliasing"]
    sources = sorted(p for p in build.glob("aot_*.c") if re.fullmatch(r"aot_(cold\d+|hot\d+|extra|rt|tab)\.c", p.name))
    for s in sources:
        status, _ = job.call(f"{label}-gcc", ["riscv32-esp-elf-gcc", *flags,
                                              "-Os" if s.name.startswith("aot_cold") else "-O2",
                                              "-c", s.name, "-o", s.name + ".obj"], build)
        if status:
            return
        job.lines.pop()
    job.call(f"{label}-ar", ["riscv32-esp-elf-ar", "rcs", "libmachine.a", *[s.name + ".obj" for s in sources]], build)
    job.call(f"{label}-pack", [*PY, r.modules / "pack.py", build / "libmachine.a", build, build / "module",
                               "--flags", r.flags], build)
    job.sizes(build, f"{label}/")


def qemu_tree(job):
    fake = job.work / "qemu"
    (fake / "build").mkdir(parents=True)
    (fake / "build/qgen").symlink_to(job.r.qgen)
    (fake / "pc-bios").symlink_to(job.r.qemu / "pc-bios")
    return fake


def copy(source, target, *names):
    target.mkdir(parents=True, exist_ok=True)
    for name in names:
        shutil.copy(source / name, target / name)


def generated(job, work, env, folders):
    job.call("merge", [*PY, job.r.tools / "merge.py"], WORK=work, **env)
    out = work / env.get("O", "out")
    job.call("glue", [*PY, job.r.tools / "glue.py", out], WORK=work, **env)
    for name in folders:
        job.keep(work / name, name)
    size_module(job, out, "module")


def wolf(job, program):
    r, work = job.r, job.work / "w"
    copy(r.captures / "wolfaot/run/t1", work / "run/t1", "mem.bin", "trace.txt")
    job.call("unlz", [r.frinc, "unlz", program, work / "wolf.bin", work / "wolf.rel"])
    job.call("seeds", [*PY, r.tools / "seeds.py", work / "run/t1/mem.bin", work / "run/t1/trace.txt"], WORK=work)
    job.call("gen", [r.source / "qgen/gen.sh"], QEMU=qemu_tree(job), WORK=work)
    generated(job, work, {}, ("g/gen", "g/gen2", "out"))


def pftest(job):
    r, work = job.r, job.work / "w"
    copy(r.source / "tests/pf", work / "pf", "pftest.asm", "none.rel")
    copy(r.captures / "wolfaot/run/pft", work / "run/pft", "mem.bin", "trace.txt")
    env = {"PF": 1, "G": "gpf", "O": "outpf"}
    job.call("nasm", ["nasm", "-f", "bin", "-l", "pf.lst", "-o", "PFTEST.COM", "pftest.asm"], work / "pf")
    job.call("seeds", [*PY, r.tools / "seeds.py", work / "run/pft/mem.bin", work / "run/pft/trace.txt"],
             WORK=work, **env)
    job.call("gen", [r.source / "qgen/gen.sh"], QEMU=qemu_tree(job), WORK=work, G="gpf")
    generated(job, work, env, ("gpf/gen", "gpf/gen2", "outpf"))


def topbench(job):
    r, work = job.r, job.work / "w"
    for name in ("menu", "loop", "disk2"):
        copy(r.captures / "aot/run" / name, work / "run" / name, "mem.bin", "trace.txt")
    copy(r.captures / "aot", work, "hot.txt", "bad.txt")
    job.call("topbench-gen", [r.source / "qgen/topbench-gen.sh"], QEMU=qemu_tree(job), WORK=work)
    for name in ("gen", "gen2", "out"):
        job.keep(work / name, name)
    size_module(job, work / "out", "module")


def wolf_irq(job):
    r, work = job.r, job.work / "w"
    night, old = work / "night", work / "wolfaot"
    shutil.copytree(r.captures / "night/src/wolfaot", night / "src/wolfaot")
    library = "wfw-wolfaot/build/wolfaot/esp-idf/machine/libmachine.a"
    copy(r.captures / "night" / Path(library).parent, night / Path(library).parent, "libmachine.a")
    shutil.copytree(r.captures / "wolfaot/g", old / "g", ignore=shutil.ignore_patterns("gen*"))
    copy(r.captures / "wolfaot/run/t1", old / "run/t1", "trace.txt")
    copy(r.captures / "wolfaot", old, "wolf.rel")
    (old / "qgen").mkdir()
    (old / "qgen/gen").symlink_to(r.qgen)
    (work / "aot/qemu").mkdir(parents=True)
    (work / "aot/qemu/pc-bios").symlink_to(r.qemu / "pc-bios")
    irq, segments = work / "irq", work / "segments"
    job.call("wolf_irq", [*PY, r.modules / "wolf_irq.py", night, irq, "--flags", r.flags])
    functions = "260 241 242 238 244 245 25 259 258 263 247 520 264 364 558".split()
    job.call("segments", [*PY, r.modules / "segments.py", irq, segments, "--flags", r.flags, "--functions", *functions])
    for label, folder in (("irq", irq), ("segments", segments)):
        job.keep(folder / "generated", label)
        if (folder / "wolf.a").is_file():
            job.call(f"{label}-pack", [*PY, r.modules / "pack.py", folder / "wolf.a", folder / "generated",
                                       folder / "module", "--flags", r.flags])
            job.sizes(folder, f"{label}/")


def jobs(run):
    found = [
        ("emitter/j1", emitter, "wolfaot/gpf/seeds2.txt", "wolfaot/gpf/mem2.bin"),
        ("emitter/j3", emitter, "wolfaot/g/seeds2.txt", "wolfaot/g/mem2.bin"),
    ]
    for producer, image, name, extra in (
        ("flat", "dos", "DOS/MORE.COM", []),
        ("full-blocks", "dos", "DOS/RAMDRIVE.SYS", ["--full-blocks"]),
        ("dos-banks", "alleycat", "CAT.EXE", ["--dos-banks"]),
        ("dos-driver", "dos", "DOS/RAMDRIVE.SYS", ["--dos-driver"]),
        ("dos-primary", "dos", "DOS/MWAV.EXE", ["--full-blocks", "--dos-primary"]),
        ("dos-short-read", "dos", "DOS/SORT.EXE", ["--full-blocks", "--dos-short-read"]),
        ("mz-member", "dos", "DOS/DEFRAG.EXE", ["--full-blocks", "--mz-member", "4096"]),
        ("ne-segment", "windows", "WINDOWS/WINHELP.EXE", ["--ne-segment", "23"]),
    ):
        found.append((f"{producer}/{Path(name).name}", translate, run.guest(image, name), *extra))
    kernel, boot = run.guest("dos", "MSDOS.SYS"), run.guest("dos", "IO.SYS")
    volume = FAT((run.inputs / "dos.img").read_bytes())
    sector = run.out / "guest/vbr.bin"
    sector.write_bytes(bytes(volume.data[volume.base:volume.base + 512]))
    for name, source, extra in (("msdos622", kernel, ["--msdos622"]),
                                ("msdos622-blocks", kernel, ["--msdos622-blocks"]),
                                ("dos-boot", boot, ["--dos-boot", sector]),
                                ("boot-body", boot, ["--dos-boot", sector, "--boot-body"])):
        found.append((f"{name}/{source.name}", translate, source, *extra))
    version = run.guest("windows", "WINDOWS/WINVER.EXE")
    single = run.out / "guest/ne-items/WINVER.EXE"
    single.parent.mkdir(parents=True)
    shutil.copyfile(version, single)
    found.append(("ne-batch/WINVER.EXE", ne_batch, single))
    found.append(("ne-bundle/WINVER.EXE", ne_bundle, version))
    found.append(("le-module/WIN386.INT13.2", le, "le_module.py",
                  run.guest("windows", "WINDOWS/SYSTEM/WIN386.EXE"), "INT13", "2"))
    found.append(("le32full/VPMTD.386._.2", le, "le32full.py",
                  run.guest("windows", "WINDOWS/SYSTEM/VPMTD.386"), "", "2"))
    found += [("chain/wolf", wolf, run.guest("wolf", "WOLF3D.EXE")), ("chain/pftest", pftest),
              ("chain/topbench", topbench), ("chain/wolf-irq", wolf_irq)]
    return found


def ne_batch(job, single):
    r = job.r
    signed(job, "ne-batch", "ne-batch.py", single.parent, job.work / "ne", "--flags", r.flags,
           "--jobs", "1")


def ne_bundle(job, source):
    signed(job, "ne-bundle", "ne-bundle.py", source, job.work / "bundle.bin", "--generation", "1")


def le(job, tool, source, member, ordinal):
    signed(job, tool, tool, source, job.work / "payload.bin", "--member", member, "--object", ordinal)


def execute(run, name, function, *args):
    job = Job(run, name)
    try:
        function(job, *args)
    except (OSError, subprocess.TimeoutExpired) as error:
        job.lines.append(f"job\tfailed\t{job.clean(str(error))}")
    (job.out / "result").write_text("".join(line + "\n" for line in job.lines))
    shutil.rmtree(job.work)
    return job


def record(args):
    run = Run(args)
    run.out.mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        done = list(pool.map(lambda j: execute(run, *j), jobs(run)))
    for job in done:
        bad = [x.split("\t")[0] for x in job.lines if not x.startswith("size") and "\texit 0\t" not in x]
        files = sum(1 for p in job.out.rglob("*") if p.is_file()) - 1
        print(f"{job.name}: {files} files" + (f", failed: {' '.join(bad)}" if bad else ""))
    print(f"{len(done)} jobs recorded in {run.out}")


def files(root):
    return {p.relative_to(root) for p in root.rglob("*") if p.is_file()}


def diff(args):
    a, b = args.a / "out", args.b / "out"
    left, right = files(a), files(b)
    differ = sorted(left ^ right) + sorted(p for p in left & right if not filecmp.cmp(a / p, b / p, shallow=False))
    for path in differ:
        print(f"DIFFER {path}")
    print(f"{len(left | right)} files, {len(differ)} differ")
    sys.exit(1 if differ or not left else 0)


def main():
    cli = argparse.ArgumentParser()
    commands = cli.add_subparsers(required=True)
    one = commands.add_parser("record")
    one.set_defaults(run=record)
    for option in ("tools", "inputs", "out"):
        one.add_argument("--" + option, required=True, type=Path)
    one.add_argument("--source", type=Path, default=ROOT / "x86bart")
    one.add_argument("--jobs", type=int, default=8)
    two = commands.add_parser("diff")
    two.set_defaults(run=diff)
    two.add_argument("a", type=Path)
    two.add_argument("b", type=Path)
    args = cli.parse_args()
    args.run(args)


if __name__ == "__main__":
    main()
