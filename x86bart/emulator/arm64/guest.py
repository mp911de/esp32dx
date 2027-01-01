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
from enum import Enum
from pathlib import Path

import fat_disk_image
import overrun

BART = Path(__file__).resolve().parents[2]
BUILD = BART.parent / "firmware/build/emulator"

DISK = 67092480
TOOLCHAIN = max((Path.home() / ".espressif/tools/riscv32-esp-elf").glob("*/*/bin"))
JOBS = os.cpu_count()
TRANSLATORS = [*sorted((BART / "runtime").glob("*.[ch]")), BART / "modules/abi.h", BART.parent / "firmware/version.txt", Path(overrun.__file__)]
SUITE = BART.parent / "firmware/build/bart-verify/mac"
CLETS, QGEN, LISA, FRINC = (SUITE / name for name in (
    "frinc/cle/clets", "_deps/qemu-src/build/qgen", "lisa/lisa", "frinc/frinc"))

BACK_END = "direct"
INTERPRETER_CLOCKS = overrun.STRING_CLOCKS


class Translation(Enum):
    MISSING = "missing"
    BUILDING = "building"
    TRANSLATED = "translated"
    REFUSED = "refused"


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
        self.base, self.script, self.program, self.steps = None, None, None, []
        for kind, *rest in map(str.split, filter(None, (self.folder / "emulator.txt").read_text().splitlines())):
            if kind == "base":
                self.base = Product(build, rest[0])
            elif kind in ("run", "check"):
                self.script = self.folder / rest[0]
            else:
                self.steps.append([kind, *rest])
                if kind == "install":
                    self.program = Path(rest[1]).name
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
        return modules(self.build, self.layer(), digest(BACK_END, str(TOOLCHAIN), *TRANSLATORS, *(tool for tool in (CLETS, QGEN, LISA, FRINC) if tool.exists())))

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
        parser.add_argument("--mt32", type=Path, help="MT-32 image that flash-assets.py made, plays what the guest sends to port 0x330")
    parser.add_argument("--debug", action="store_true", help="log what the BIOS reports as well")
    given = parser.parse_args()
    options = [option for name in ("record", "report", "mt32") if recording and getattr(given, name)
               for option in (f"--{name}", getattr(given, name).resolve())] + (["--log", "debug"] if given.debug else [])
    return Product(given.build.resolve(), given.app), options


def translation_jobs(disk):
    found = []
    for name, data in fat_disk_image.Fat(disk.read_bytes()).files():
        required = name.endswith(".386") or name == "WINDOWS/SYSTEM/WIN386.EXE"
        if required or is_dos4g(data) or is_pmodew(data) or is_causeway(data):
            found.append((name.lower(), f"{Path(name).name}.bart", data, [CLETS, QGEN, LISA, FRINC, "le"], required))
        elif name == "MSDOS.SYS":
            found.append(("msdos.sys", "kernel.bart", data, [CLETS, QGEN, LISA, FRINC, "kernel"], True))
        elif is_ne(data):
            found.append((name.lower(), f"{Path(name).name}.bart", data, [CLETS, QGEN, LISA, FRINC], False))
    return found


def is_dos4g(data):
    last, pages = (int.from_bytes(data[at:at + 2], "little") for at in (2, 4))
    bound = pages * 512 - (512 - last if last else 0)
    return data[:2] == b"MZ" and data[bound:bound + 2] == b"BW" and b"DOS/4G" in data[:bound]


def is_causeway(data):
    last, pages = (int.from_bytes(data[at:at + 2], "little") for at in (2, 4))
    end = pages * 512 - (512 - last if last else 0)
    return data[:2] == b"MZ" and data[end:end + 2] in (b"LE", b"3P") and b"CauseWay" in data[:end]


def is_ne(data):
    header = int.from_bytes(data[60:64], "little")
    return data[:2] == b"MZ" and data[header:header + 2] == b"NE"


def is_flat(bartfile):
    data = bartfile.read_bytes()[:84]
    return int.from_bytes(data[80:84], "little") & 3 == 2


def is_pmodew(data):
    header = int.from_bytes(data[60:64], "little")
    return data[:2] == b"MZ" and data[header:header + 4] in (b"LE\0\0", b"PMW1") and b"PMODE/W" in data[:header]


def translation(place):
    if not place.exists():
        return Translation.MISSING, ""
    state, _, reason = (place / "row").read_text().partition(" ")
    return Translation(state), reason


def translate(folder, data, tools, label, required):
    clets, qgen, lisa, frinc, *kind = tools
    if not all(tool.exists() for tool in (clets, qgen, lisa, frinc)):
        raise SystemExit(f"Build the BART suite first: {sys.executable} {BART / 'tests/verify.py'} focused")
    folder.mkdir()
    program, cle, ir, tier = (folder / name for name in ("in", "p.cle", "p.ir", "t.ir"))
    program.write_bytes(data)
    (folder / "work").mkdir()
    state, reason = Translation.BUILDING, ""
    kernel = kind == ["kernel"]
    for step in ([clets, *(["--format", *kind] if kind else []), program, "-o", cle], [qgen, *(["--resident"] if kernel else []), cle, "-o", ir], [lisa, "--tier", "built", ir, "-o", tier],
                 [frinc, f"--backend={BACK_END}", *(["--most=1"] if kernel else []), "-j", "2", "-w", folder / "work", cle, tier, "-o", folder / "b.bin"]):
        done = subprocess.run(step, check=False, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if done.returncode and required:
            raise SystemExit(f"{label}: {step[0].name} failed with {done.returncode}\n{done.stdout[-2000:]}")
        if done.returncode:
            state, reason = Translation.REFUSED, "".join(done.stdout.strip().splitlines()[-1:]).replace(str(folder), "")
            break
    if state is Translation.BUILDING:
        state = Translation.TRANSLATED
        (folder / "overrun").write_text(str(overrun.longest(tier)))
    for name in (program, cle, ir, tier, folder / "t.report.txt"):
        name.unlink(missing_ok=True)
    shutil.rmtree(folder / "work", ignore_errors=True)
    (folder / "row").write_text(f"{state.value} {reason}" if state is Translation.REFUSED else state.value)


def modules(build, disk, tools):
    def make(folder):
        os.environ["PATH"] = f"{TOOLCHAIN}{os.pathsep}{os.environ['PATH']}"
        folder.mkdir()

        def one(job):
            label, name, data, command, required = job
            translations, key = build / "translations", digest(tools, data, *command)
            if translation(translations / key)[0] is Translation.MISSING:
                kept(translations, key, lambda place: translate(place, data, command, label, required))
            state, reason = translation(translations / key)
            if state is Translation.TRANSLATED:
                (folder / name).symlink_to(translations / key / "b.bin")
            return state, f"{name} {label} {state.value}{' ' + reason if state is Translation.REFUSED else ''}"

        found = translation_jobs(disk)
        say(f"translate {len(found)} programs")
        with ThreadPoolExecutor(JOBS) as pool:
            rows = list(pool.map(one, found))
        refused = sum(state is Translation.REFUSED for state, _ in rows)
        if refused == len(rows):
            raise SystemExit("no program was translated")
        (folder / "modules.txt").write_text("\n".join(row for _, row in rows))
        say(f"translated {len(rows) - refused} refused {refused}")

    return kept(build / "modules", digest(disk.name, tools), make)
