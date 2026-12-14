#!/usr/bin/env python3
import argparse
import io
import json
import os
import re
import subprocess
import sys
import tempfile
import time
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
EDX = HERE / "edx"
SOFTWARE = ROOT / "software"
WORK = ROOT / "firmware" / "build" / "bootstrap"
FREEDOS = ROOT / "firmware" / "build" / "native" / "freedos-cdrom.img"
BASELINE = ROOT / "firmware" / "native" / "baseline.json"
DISK = "baseline.img"
DISK_MIB = 512

ENTER = "28,-28"
ESC = "1,-1"
F3 = "61,-61"
ALT = 56
TAB = "15,-15"
DOWN = "80,-80"
UP = "72,-72"


class Failed(Exception):
    pass


def edx(*args, capture=True, timeout=600):
    result = subprocess.run([str(EDX), *args], capture_output=capture, text=True, check=False,
                            timeout=timeout)
    if result.returncode != 0:
        raise Failed(f"edx {' '.join(args)} failed: {(result.stderr or result.stdout).strip()}")
    return result.stdout


def screen():
    return edx("kvm", "text")


def shot(name):
    path = WORK / "shots" / f"{name}.jpg"
    path.parent.mkdir(parents=True, exist_ok=True)
    path.unlink(missing_ok=True)
    edx("kvm", "screenshot", "-o", str(path))
    return path


def step(name, wait=None, keys=None, text=None, timeout=60, absent=None, layout="de"):
    actions = []
    if keys:
        actions.append({"keys": keys})
    if text:
        actions.append({"type": text})
    entry = {"timeout": timeout}
    if actions:
        entry["do"] = actions
    conditions = {}
    if wait or absent:
        check = {}
        if wait:
            check["text"] = [wait] if isinstance(wait, str) else list(wait)
        if absent:
            check["no_text"] = [absent] if isinstance(absent, str) else list(absent)
        conditions["ready"] = check
        entry["wait"] = "ready"
    script = {"layout": layout, "conditions": conditions, "steps": [entry]}
    with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False) as file:
        json.dump(script, file)
    try:
        edx("kvm", "script", file.name, timeout=timeout + 60)
    except Failed as error:
        path = shot(f"failed-{name}")
        raise Failed(f"{name}: {error}\nScreen:\n{screen()}\nScreenshot: {path}") from error
    finally:
        os.unlink(file.name)
    print(f"ok {name}", flush=True)


def status():
    lines = dict(line.split(None, 1) for line in edx("status").splitlines() if " " in line.strip())
    return lines


def summary(text):
    return " | ".join(line.strip() for line in text.splitlines() if line.strip())[:240]


def react(name, rules, done, timeout, every=10):
    started = time.monotonic()
    last = None
    boot = None
    while time.monotonic() - started < timeout:
        state = status()
        uptime = int(state.get("uptime_ms", "0"))
        if boot is not None and uptime < boot:
            raise Failed(f"{name}: the Device restarted, reset reason {state.get('reset')}")
        boot = uptime
        text = screen()
        brief = summary(text)
        if brief != last:
            print(f"[{time.monotonic() - started:5.0f}s] {brief}", flush=True)
            last = brief
        if re.search(done, text):
            print(f"ok {name}", flush=True)
            return text
        for pattern, action in rules:
            if re.search(pattern, text):
                action()
                last = None
                break
        time.sleep(every)
    path = shot(f"failed-{name}")
    raise Failed(f"{name}: no end after {timeout} s\nScreen:\n{screen()}\nScreenshot: {path}")


def floppy(path):
    if path:
        edx("floppy", "mount", path)
    else:
        edx("floppy", "eject")


def fat_file(path):
    sys.path.insert(0, str(ROOT / "firmware" / "native"))
    from importlib import import_module
    return import_module("net-fat").Fat(FREEDOS.read_bytes()).read(path)


def answer_file():
    layers = json.loads(BASELINE.read_text())["layers"]
    steps = next(layer["steps"] for layer in layers if layer["name"] == "windows")
    text = next(step["write"]["text"] for step in steps if step.get("write", {}).get("path") == "BASE.SHH")
    return text.replace("\n", "\r\n")


def stage():
    media = WORK / "media"
    folders = {
        "drivers": {
            "CTMOUSE.EXE": zipfile.ZipFile(io.BytesIO(fat_file("PACKAGES/BASE/CTMOUSE.ZIP"))).read("BIN/CTMOUSE.EXE"),
            "UDVD2.SYS": fat_file("FREEDOS/BIN/UDVD2.SYS"),
            "BASE.SHH": answer_file().encode("ascii"),
        },
        "monkey1": {name.upper(): (SOFTWARE / "monkey" / name).read_bytes()
                    for name in ("install.bat", "_install.bat", "monkey.exe", "000.lfl", "901.lfl", "902.lfl",
                                 "903.lfl", "904.lfl", "disk01.lec")},
        "sokoban": {path.name.upper(): path.read_bytes() for path in sorted((SOFTWARE / "sokoban").iterdir())},
        "alleycat": {"CAT.EXE": (SOFTWARE / "alleycat" / "cat.exe").read_bytes()},
    }
    for disk in (2, 3, 4):
        folders[f"monkey{disk}"] = {f"DISK0{disk}.LEC": (SOFTWARE / "monkey" / f"disk0{disk}.lec").read_bytes()}
    files = {f"dos/DOS{n}.IMG": SOFTWARE / "msdos-6.22-de" / f"Disk0{n}.img" for n in (1, 2, 3)}
    files |= {f"win/WIN{n}.IMG": SOFTWARE / "mswfw-3.11-de" / f"mswfw_3.11_de_disk{n}.img" for n in range(1, 10)}
    for folder, content in folders.items():
        for name, data in content.items():
            target = media / folder / name
            target.parent.mkdir(parents=True, exist_ok=True)
            if not target.exists() or target.read_bytes() != data:
                target.write_bytes(data)
            files[f"{folder}/{name}"] = target
    return files


def listing(path):
    try:
        return {line.split()[-1]: line.split()[0] for line in edx("storage", "list", path).splitlines() if line.strip()}
    except Failed:
        return None


def media():
    files = stage()
    present = {}
    for remote, local in files.items():
        folder, name = remote.rsplit("/", 1)
        if folder not in present:
            present[folder] = listing(f"/setup/{folder}")
            if present[folder] is None:
                edx("storage", "mkdir", f"/setup/{folder}")
                present[folder] = {}
        size = present[folder].get(name)
        if size == str(local.stat().st_size):
            continue
        if size is not None:
            raise Failed(f"/setup/{remote} differs from {local}. Delete it by hand.")
        print(f"upload /setup/{remote}", flush=True)
        edx("storage", "upload", str(local), f"/setup/{remote}", timeout=1200)


def press(keys):
    return lambda: step("press", keys=keys, timeout=20)


def insert(path):
    def act():
        floppy(path)
        step(f"insert {path}", keys=ENTER, timeout=20)
    return act


def eject():
    floppy(None)
    step("eject", keys=ENTER, timeout=20)


def disk():
    images = {line.split()[-1] for line in edx("hdd", "list").splitlines()[1:] if line.strip()}
    if DISK not in images:
        edx("hdd", "create", str(DISK_MIB), "--name", DISK, timeout=900)
    edx("hdd", "select", DISK)


def dos():
    floppy("/setup/dos/DOS1.IMG")
    edx("reset")
    react("dos", [
        (r"Willkommen zum Setup", press(ENTER)),
        (r"Nichtzugeordneten Speicherplatz konfigurieren", press(ENTER)),
        (r"Setup wird Ihren Computer jetzt neu starten", press(ENTER)),
        (r"Die Einstellungen sind richtig", press(ENTER)),
        (r"im folgenden Verzeichnis", press(ENTER)),
        (r"Setup-Diskette 2", insert("/setup/dos/DOS2.IMG")),
        (r"Setup-Diskette 3", insert("/setup/dos/DOS3.IMG")),
        (r"Entfernen Sie (alle )?Disketten", eject),
        (r"MS-DOS 6.22 ist jetzt installiert|Setup ist abgeschlossen", press(ENTER)),
    ], r"C:\\>", timeout=3600)


PROMPT = r"C:\\>$"


def dos_command(command, wait=PROMPT, timeout=120):
    step(command, text=command + "\r", wait=wait, timeout=timeout)


def prompt():
    step("prompt", wait=PROMPT, timeout=300)


def lines(path, entries):
    for entry in entries:
        dos_command(f"ECHO {entry}>>{path}")


def drivers():
    prompt()
    floppy("/setup/drivers")
    dos_command("COPY A:\\CTMOUSE.EXE C:\\DOS")
    dos_command("COPY A:\\UDVD2.SYS C:\\DOS")
    floppy(None)
    lines("C:\\CONFIG.SYS", ["DEVICE=C:\\DOS\\EMM386.EXE NOEMS", "DOS=UMB",
                             "DEVICEHIGH=C:\\DOS\\UDVD2.SYS /D:MSCD001"])
    lines("C:\\AUTOEXEC.BAT", ["LH C:\\DOS\\MSCDEX.EXE /D:MSCD001 /L:D", "LH C:\\DOS\\CTMOUSE.EXE",
                               "SET BLASTER=A220 I5 D1 H5 T6"])
    reboot()


def windows():
    prompt()
    floppy("/setup/drivers")
    dos_command("COPY /Y A:\\BASE.SHH C:\\")
    dos_command("IF EXIST C:\\WINDOWS\\NUL DELTREE /Y C:\\WINDOWS", timeout=300)
    dos_command("IF NOT EXIST C:\\WFWSRCE\\NUL MD C:\\WFWSRCE")
    for disk in range(1, 10):
        floppy(f"/setup/win/WIN{disk}.IMG")
        dos_command("COPY /Y A:\\*.* C:\\WFWSRCE", timeout=600)
    floppy(None)
    dos_command("C:\\WFWSRCE\\SETUP /H:C:\\BASE.SHH /S:C:\\WFWSRCE /C", wait=r"C:\\WINDOWS>$", timeout=7200)
    reboot()


def games():
    prompt()
    for folder in ("SOKOBAN", "ALLEYCAT"):
        floppy(f"/setup/{folder.lower()}")
        dos_command(f"IF NOT EXIST C:\\{folder}\\NUL MD C:\\{folder}")
        dos_command(f"COPY /Y A:\\*.* C:\\{folder}", timeout=300)
    floppy("/setup/monkey1")
    dos_command("A:", wait=r"A:\\>$")
    step("INSTALL C:", text="INSTALL C:\r", timeout=30)
    pause = r"beliebige[^\n]*\s*$"
    react("monkey", [
        *((rf'"Disk {disk}" in Drive\s*\n[^\n]*\n[^\n]*{pause}', insert(f"/setup/monkey{disk}")) for disk in (2, 3, 4)),
        (pause, press(ENTER)),
    ], r"successfully installed[\s\S]*C:\\[^\n]*>\s*$", timeout=1800)
    floppy(None)
    dos_command("CD \\")


def reboot():
    edx("reset")
    step("restart", wait="Starten von MS-DOS", timeout=120)
    prompt()


def main():
    parser = argparse.ArgumentParser(description="Install the baseline on the Device with edx only.")
    parser.add_argument("phase", nargs="*", help="Phases to run. Default: all.")
    args = parser.parse_args()
    if not os.environ.get("EDX_TARGET"):
        parser.error("Set EDX_TARGET to the Device address.")
    phases = PHASES if not args.phase else [p for p in PHASES if p.__name__ in args.phase]
    for phase in phases:
        started = time.monotonic()
        print(f"== {phase.__name__}", flush=True)
        phase()
        print(f"== {phase.__name__} done in {time.monotonic() - started:.0f} s", flush=True)
    return 0


PHASES = [disk, media, dos, drivers, windows, games]


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Failed as error:
        print(error, file=sys.stderr)
        sys.exit(1)
