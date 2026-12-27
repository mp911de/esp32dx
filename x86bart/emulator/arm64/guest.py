import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import fat_disk_image

BART = Path(__file__).resolve().parents[2]
BUILD = BART.parent / "firmware/build/emulator"
sys.path.insert(0, str(BART / "tools"))
import dos622
import dosblocks
import le
import rvmodule
import seal

DISK = 67092480
TOOLCHAIN = max((Path.home() / ".espressif/tools/riscv32-esp-elf").glob("*/*/bin"))
FLAGS = ["-march=rv32imafc_zicsr_zifencei", "-mabi=ilp32f"]
JOBS = os.cpu_count()
TRANSLATORS = [*sorted((BART / "tools").glob("*.py")), *sorted((BART / "runtime").glob("*.[ch]")),
               *(BART / "modules" / name for name in ("le-ops.h", "le-frame.h", "pack.py", "abi.h")),
               BART.parent / "firmware/version.txt"]
SUITE = BART.parent / "firmware/build/bart-verify/mac"
CLETS, QGEN, LISA, FRINC, EMIT = (SUITE / name for name in (
    "frinc/cle/clets", "_deps/qemu-src/build/qgen", "lisa/lisa", "frinc/frinc", "_deps/qemu-src/build/qgen-emit"))


def say(message):
    print(f"[{time.strftime('%Y-%m-%d %H:%M:%S')}] [INFO] [main] guest: {message}", flush=True)


def digest(*parts):
    key = hashlib.sha256()
    for part in parts:
        data = part.read_bytes() if isinstance(part, Path) else str(part).encode()
        key.update(len(data).to_bytes(8, "little") + data)
    return key.hexdigest()


def kept(folder, key, make):
    place = folder / key
    if not place.exists():
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=folder) as temp:
            make(Path(temp) / "new")
            try:
                (Path(temp) / "new").rename(place)
            except OSError:
                if not place.exists():
                    raise
    return place


class Product:
    def __init__(self, build, name):
        self.build, self.name, self.folder = build, name, build / "software" / name
        self.base, self.script, self.steps = None, None, []
        for kind, *rest in map(str.split, filter(None, (self.folder / "emulator.txt").read_text().splitlines())):
            if kind == "base":
                self.base = Product(build, rest[0])
            elif kind in ("run", "check"):
                self.script, self.drivers = self.folder / rest[0], kind == "check"
            else:
                self.steps.append([kind, *rest])
        used = []
        for kind, name, *rest in self.steps:
            if kind == "floppy":
                used += rest
            else:
                script = (self.folder / name).read_text()
                used += [name, *rest[1:], *(line[7:] for line in script.splitlines() if line.startswith("floppy "))]
        made = {name for kind, name, *_ in self.steps if kind == "floppy"}
        files = sorted({name for name in used if name not in made and name != "-"})
        self.key = digest(self.base.key if self.base else DISK, *self.steps, *files, *(self.folder / name for name in files))

    def layer(self):
        return kept(self.build / "disks", f"{self.key}.img", self.install)

    def install(self, disk):
        if self.base:
            shutil.copyfile(self.base.layer(), disk)
        else:
            with disk.open("wb") as file:
                file.truncate(DISK)
        say(f"install {self.name}")
        stage = disk.parent / "stage"
        stage.mkdir()
        for file in self.folder.iterdir():
            (stage / file.name).symlink_to(file)
        for kind, name, *rest in self.steps:
            if kind == "floppy":
                (stage / name).write_bytes(fat_disk_image.floppy({n: (self.folder / n).read_bytes() for n in rest}))
                continue
            floppy = ["--floppy", rest[1]] if rest[1:] else []
            done = subprocess.run([*machine(self.build, "install"), disk, self.folder / name, *floppy],
                                  cwd=stage, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=False)
            if done.returncode:
                raise SystemExit(f"{self.name} failed\n{done.stdout[-2000:]}")
            if rest[0] not in {path for path, _ in fat_disk_image.Fat(disk.read_bytes()).files()}:
                raise SystemExit(f"{self.name} left no {rest[0]}\n{done.stdout[-2000:]}")

    def modules(self):
        return modules(self.build, self.layer(), digest(str(TOOLCHAIN), *TRANSLATORS, *(tool for tool in (CLETS, QGEN, LISA, FRINC, EMIT) if tool.exists())))

    def play(self, mode, *options, name=None):
        given = "--report" in options
        report = Path(options[options.index("--report") + 1]) if given else self.build / "reports" / f"{self.name}-{name or mode}.json"
        report.parent.mkdir(parents=True, exist_ok=True)
        report.unlink(missing_ok=True)
        done = subprocess.run([*machine(self.build, mode), self.layer(), self.script, *options, *([] if given else ["--report", report])],
                              check=False)
        done.report = json.loads(report.read_text()) if report.exists() else {}
        say(f"report {report}")
        return done


def machine(build, mode):
    return [next(build.glob("tiny386-bart-*")), mode, build / "bios.bin", build / "vgabios.bin"]


def product(purpose, recording):
    parser = argparse.ArgumentParser(description=purpose)
    parser.add_argument("app", help="folder name under software")
    parser.add_argument("--build", type=Path, default=BUILD, help="build folder of the emulator")
    if recording:
        parser.add_argument("--record", type=Path, help="write RECORD.mov and RECORD.mp4")
        parser.add_argument("--report", type=Path, help="write the figures of the run as JSON")
    parser.add_argument("--debug", action="store_true", help="log what the BIOS reports as well")
    given = parser.parse_args()
    options = [option for name in ("record", "report") if recording and getattr(given, name)
               for option in (f"--{name}", getattr(given, name).resolve())] + (["--log", "debug"] if given.debug else [])
    return Product(given.build.resolve(), given.app), options


def jobs(disk):
    found = []
    for name, data in fat_disk_image.Fat(disk.read_bytes()).files():
        if name.endswith(".386") or name == "WINDOWS/SYSTEM/WIN386.EXE":
            for member, image in le.modules(data).items():
                for ordinal, item in enumerate(image.objects, 1):
                    if item.code32:
                        found.append((f"{Path(name).stem}-{member}-{ordinal}".lower(), f"l{len(found):03}.bin", data, [
                            "tools/le32full.py", "IN", "OUT", "--member", member, "--object", ordinal, "--host-code", "HOST"]))
        elif name == "MSDOS.SYS":
            found.append(("msdos.sys", "bhma.bin", data, [CLETS, QGEN, LISA, EMIT, "--tier", "loops"]))
        elif windows(data):
            found.append((name.lower(), f"{Path(name).name}.bart", data, [CLETS, QGEN, LISA, FRINC]))
    return found


def windows(data):
    header = int.from_bytes(data[60:64], "little")
    return data[:2] == b"MZ" and data[header:header + 2] == b"NE"


def bartfile(folder, data, tools):
    clets, qgen, lisa, frinc = tools
    if not all(tool.exists() for tool in tools):
        raise SystemExit(f"Build the BART suite first: {sys.executable} {BART / 'tests/verify.py'} focused")
    folder.mkdir()
    program, cle, ir, tier = (folder / name for name in ("in", "p.cle", "p.ir", "t.ir"))
    program.write_bytes(data)
    (folder / "work").mkdir()
    row = "translated"
    for step in ([clets, program, "-o", cle], [qgen, cle, "-o", ir], [lisa, "--tier", "none", ir, "-o", tier],
                 [frinc, "-j", "2", "-w", folder / "work", cle, tier, "-o", folder / "b.bin"]):
        done = subprocess.run(step, check=False, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if done.returncode:
            row = f"refused {''.join(done.stdout.strip().splitlines()[-1:]).replace(str(folder), '')}"
            break
    for name in (program, cle, ir, tier, folder / "t.report.txt"):
        name.unlink(missing_ok=True)
    shutil.rmtree(folder / "work", ignore_errors=True)
    (folder / "row").write_text(row)


def kernel(folder, data, tools):
    clets, qgen, lisa, emit, *tier = tools
    work = folder / "work"
    (work / "code").mkdir(parents=True)
    program, cle, ir, lowered = (work / name for name in ("in", "p.cle", "p.ir", "t.ir"))
    program.write_bytes(data)
    for step in ([clets, "--format", "kernel", program, "-o", cle], [qgen, cle, "-o", ir], [lisa, *tier, ir, "-o", lowered],
                 [emit, lowered, work / "code"]):
        subprocess.run(step, check=True, stdout=subprocess.DEVNULL)
    _, origin, copied = dos622.layout(data)
    segment = dosblocks.SEGMENT
    base = segment * 16 + origin
    entries, bounds = dosblocks.tables(work / "code", base, len(data), 0)
    count = len(bounds)
    code = "\n".join((work / f"code/aot_gen{part}.c").read_text() for part in range(16))
    code += f"\nu32 aot_f{count}(AotState *s, u32 entry) {{ return AOT_INTERP; }}\n"
    config = (work / "code/aot_cfg.h").read_text().replace(
        f"#define AOT_FUNCS {count}\n", f"#define AOT_FUNCS {count + 1}\nu32 aot_f{count}(AotState *, u32);\n")
    dosblocks.write_unit(work, BART / "runtime", (data, base, (segment, 0), ()), code, entries, [*bounds, (copied, copied + 32)],
                         count, config + "#define AOT_MODE 1\n", segment)
    (work / "flags").write_text("\n".join(FLAGS))
    rvmodule.publish(work, work / "flags", 1, folder / "b.bin", optimize=True, quiet=True)
    shutil.rmtree(work)
    (folder / "row").write_text(f"translated {len(entries)} entries {count} functions")


def translate(folder, data, command, sealed):
    if EMIT in command:
        return kernel(folder, data, command)
    if command[0] == CLETS:
        return bartfile(folder, data, command)
    names = {"IN": folder / "in", "OUT": folder / "b.bin", "HOST": folder / "host", "FLAGS": folder / "flags"}
    folder.mkdir()
    names["IN"].write_bytes(data)
    names["FLAGS"].write_text("\n".join(FLAGS))
    done = subprocess.run([sys.executable, "-B", BART / command[0], *[str(names.get(c, c)) for c in command[1:]]],
                          check=False, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    last = "".join(done.stdout.strip().splitlines()[-1:]).replace(str(folder), "")
    if done.returncode not in (0, 3):
        raise SystemExit(f"{' '.join(map(str, command))} failed\n{done.stdout[-2000:]}")
    if done.returncode:
        names["OUT"].unlink(missing_ok=True)
    elif sealed:
        names["OUT"].write_bytes(seal.seal(names["OUT"].read_bytes()))
    names["IN"].unlink()
    names["FLAGS"].unlink()
    (folder / "row").write_text(f"{'refused' if done.returncode else 'translated'} {last}")


def modules(build, disk, tools):
    def make(folder):
        os.environ["PATH"] = f"{TOOLCHAIN}{os.pathsep}{os.environ['PATH']}"
        folder.mkdir()

        def one(job):
            label, name, data, command = job
            made = kept(build / "translations", digest(tools, data, *command, *FLAGS),
                        lambda place: translate(place, data, command, name.startswith("l")))
            for part, link in (("b.bin", name), ("host", f"{name}.host")):
                if (made / part).exists():
                    (folder / link).symlink_to(made / part)
            return f"{name} {label} {(made / 'row').read_text()}"

        found = jobs(disk)
        say(f"translate {len(found)} programs")
        with ThreadPoolExecutor(JOBS) as pool:
            rows = list(pool.map(one, found))
        if all(row.split()[2] == "refused" for row in rows):
            raise SystemExit("no program was translated")
        (folder / "modules.txt").write_text("\n".join(rows))
        say(f"translated {sum(row.split()[2] == 'translated' for row in rows)} refused {sum(row.split()[2] == 'refused' for row in rows)}")

    return kept(build / "modules", digest(disk.name, tools), make)
