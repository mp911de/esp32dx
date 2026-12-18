import concurrent.futures
import json
import os
import random
import re
import shutil
import stat
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
import zipfile
from pathlib import Path

import mac_process

IN_USE = (409, "In use by the Guest.")
LOCKED = (423, "In use by the Guest.")
UNCHANGED = (500, "The upload did not complete. The file is unchanged.")
NO_FOLDER = (404, "The file cannot be created. Its folder must exist.")


def browser(base, *steps):
    tool = Path(__file__).resolve().parent.parent / "tools" / "browser.py"
    subprocess.run([sys.executable, str(tool), base, "--wait", "#console-input:not(:disabled)", *steps], check=True)


def command(name, expected):
    return ["--click", "#console-input", "--text", name, "--key", "Enter", "--expect", f"#console-log={expected}"]


def saved(speed, fpu, safe):
    return f"Settings:\n  Speed: {speed}\n  387: {fpu}\n  Safe mode: {safe}\n"


def status(base):
    with urllib.request.urlopen(base + "api/v1/status", timeout=10) as reply:
        return json.load(reply)


def request(base, path, method="GET", data=None):
    message = urllib.request.Request(base + "api/v1/" + path, data=data, method=method)
    with urllib.request.urlopen(message, timeout=30) as reply:
        return reply.read()


def refused(base, route, method, expected, data=None):
    try:
        request(base, route, method, data)
    except urllib.error.HTTPError as error:
        answer = (error.code, error.read().decode())
        assert answer == expected, f"{method} {route} answered {answer}, not {expected}"
        return
    raise AssertionError(f"{method} {route} was accepted")


def wait_text(base, wanted, timeout=90):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        text = request(base, "screen.txt").decode()
        if re.search(wanted, text, re.MULTILINE):
            return text
        time.sleep(0.1)
    raise AssertionError(f"Guest never showed {wanted}: {text}")


def download_live(base, ready, done):
    count = 0
    first = request(base, "image/content?image=/freedos.img&path=/KERNEL.SYS")
    assert first, "KERNEL.SYS read from the active Guest medium is empty"
    while not done.is_set():
        assert request(base, "image/content?image=/freedos.img&path=/KERNEL.SYS") == first, "A file read from the active Guest medium changed"
        count += 1
        ready.set()
    return count


def type_guest(base, text):
    keys = {character: key for row, first in (("qwertyuiop", 16), ("asdfghjkl", 30), ("zxcvbnm", 44), ("1234567890", 2))
            for key, character in enumerate(row, first)}
    keys.update({" ": 57, ".": 52, "-": 12, "/": 53, "\\": 43, "\n": 28})
    for start in range(0, len(text), 8):
        codes = []
        end = min(start + 8, len(text))
        for character in text[start:end]:
            if character == ">":
                codes.extend((42, 52, -52, -42))
            else:
                key = keys[character]
                codes.extend((key, -key))
        request(base, "input/keys?codes=" + ",".join(str(code) for code in codes), "POST")
        if end < len(text):
            wait_text(base, re.escape(text[:end]), timeout=10)


class Device(mac_process.Mac):
    def __init__(self, binary, output, generation, floppy=None, storage=None, boot=True):
        environment = os.environ.copy()
        for key in ("ESP386_BIOS", "ESP386_VGA_BIOS", "ESP386_FLOPPY", "ESP386_DISK", "ESP386_CDROM"):
            environment.pop(key, None)
        environment.update(ESP386_PORT="0", ESP386_STORAGE=str(storage if storage is not None else output / "storage"),
                           ESP386_SETTINGS=str(output / "settings"), ESP386_EMBEDDED_BIOS="1")
        if floppy is not None:
            environment["ESP386_FLOPPY"] = str(floppy)
        super().__init__(binary, environment, output / f"device-{generation}.log", boot)


def main():
    if len(sys.argv) != 3:
        sys.exit("Usage: console-check.py MAC_BINARY OUTPUT")
    binary, directory = sys.argv[1:]
    output = Path(directory).resolve()
    storage = output / "storage"
    shutil.rmtree(storage, ignore_errors=True)
    storage.mkdir()
    (output / "settings").unlink(missing_ok=True)
    with Device(binary, output, 1) as device:
        assert status(device.base)["system"]["name"] == "guest", "Embedded BIOS did not start Guest on empty storage"
        browser(device.base, *command("status", saved("Full", "off", "off")),
                *command("uptime", "Up for "), *command("speed 16mhz", "Settings saved."),
                *command("387 on", "> 387 on"), *command("safe on", "> safe on"),
                *command("speed 99mhz", "Usage: speed default|16mhz|33mhz|40mhz"),
                *command("status", saved("16 MHz", "on", "on")),
                *command("help", "cdrom [PATH|-]"), *command("cdrom", "CD-ROM drive: empty"),
                *command("reset", "Guest reset."))
        log = device.path.read_text()
        assert "> uptime" in log and "Guest reset." in log, "Browser output did not reach serial stdout"
    with Device(binary, output, 2) as device:
        assert status(device.base)["system"]["name"] == "recovery", "Safe mode did not suppress Guest after restart"
        browser(device.base, *command("status", saved("16 MHz", "on", "on")),
                *command("safe off", "Settings saved."))
    with Device(binary, output, 3) as device:
        system = status(device.base)["system"]
        assert system["name"] == "guest" and system["speed"] == device.clock("16mhz") and system["fpu"], system
        browser(device.base, *command("status", "Guest: running, 16 MHz" if device.timed else "Guest: running, Full"),
                *command("speed 33mhz", "Settings saved."), *command("status", "  Speed: 33 MHz"),
                *command("speed 40mhz", "> speed 40mhz"), *command("status", "  Speed: 40 MHz"),
                *command("forget", "Settings forgotten."))
    with Device(binary, output, 4) as device:
        system = status(device.base)["system"]
        assert system["name"] == "guest" and system["speed"] == "default" and not system["fpu"], system
        browser(device.base, *command("status", saved("Full", "off", "off")),
                *command("floppy -", "Drive A: empty"), *command("cdrom -", "CD-ROM drive: empty"),
                *command("unknown", "Unknown command: unknown. Type help."),
                "--click", "#console-input", "--text", "reboot", "--key", "Enter")
        assert device.process.wait(timeout=5) == 0, "Debug console reboot did not exit Mac process"
        assert "Device rebooting." in device.path.read_text(), "Reboot output did not reach serial stdout"
    native = Path(__file__).resolve().parent.parent / "build" / "native"
    floppy = storage / "freedos.img"
    shutil.copyfile(native / "freedos.img", floppy)
    payload = random.Random(386).randbytes(128 * 1024 * 1024)
    with Device(binary, output, 5, floppy=floppy) as device:
        wait_text(device.base, "Do you want to proceed")
        type_guest(device.base, "n\n")
        wait_text(device.base, r"^A:\\>")
        request(device.base, "files/content?path=/bulk.bin", "PUT", payload)
        active = floppy.read_bytes()
        refused(device.base, "files?path=/freedos.img", "DELETE", IN_USE)
        refused(device.base, "files/content?path=/freedos.img", "PUT", IN_USE, b"new")
        assert floppy.read_bytes() == active, "File explorer changed an active Guest medium"
        locked = storage / "locked.txt"
        locked.write_bytes(b"old")
        os.chflags(locked, stat.UF_IMMUTABLE)
        try:
            refused(device.base, "files/content?path=/locked.txt", "PUT", UNCHANGED, b"new")
        finally:
            os.chflags(locked, 0)
        assert locked.read_bytes() == b"old", "A failed upload changed a file that cannot be replaced"
        refused(device.base, "files/content?path=/absent/new.txt", "PUT", NO_FOLDER, b"new")
        left = sorted(path.name for path in storage.rglob("*") if path.name in ("absent", "new.txt") or path.suffix == ".part")
        assert not left, f"Refused uploads left {left}"
        print("ok   an upload over an active medium answers 409, over a locked file 500, into a missing folder 404, each leaves the files as they were")
        started = json.loads(request(device.base, "files/zip?path=/bulk.bin", "POST"))
        assert started["state"] == "running", started
        ready = threading.Event()
        done = threading.Event()
        with concurrent.futures.ThreadPoolExecutor(max_workers=1) as readers:
            download = readers.submit(download_live, device.base, ready, done)
            try:
                assert ready.wait(timeout=10), "File explorer could not read the active Guest medium"
                type_guest(device.base, "echo storage-ok>lock.txt\n")
                type_guest(device.base, "type lock.txt\n")
                wait_text(device.base, r"^storage-ok\s*$", timeout=30)
            finally:
                done.set()
            assert download.result() > 1, "File explorer reads did not overlap Guest disk commands"
        during = json.loads(request(device.base, "files/job"))
        assert during["state"] == "running", "Zip completed before Guest disk readback, overlap was not proven"
        refused(device.base, "files/content?path=/freedos.img", "GET", LOCKED)
        downloaded = storage / "freedos.img"
        print("ok   Guest wrote and read its floppy during File explorer reads inside that image and a zip, the whole image answers 423")
        deadline = time.monotonic() + 60
        while time.monotonic() < deadline:
            job = json.loads(request(device.base, "files/job"))
            if job["state"] != "running":
                break
            time.sleep(0.1)
        assert job["state"] == "done", job
        assert request(device.base, "files/content?path=/bulk.bin") == payload
        with zipfile.ZipFile(storage / "bulk.bin.zip") as archive:
            assert archive.read("bulk.bin") == payload, "Concurrent zip changed File explorer data"
    with Device(binary, output, 6, floppy=downloaded) as device:
        wait_text(device.base, "Do you want to proceed")
        type_guest(device.base, "n\n")
        wait_text(device.base, r"^A:\\>")
        type_guest(device.base, "type lock.txt\n")
        wait_text(device.base, r"^storage-ok\s*$")
    (output / "settings").write_text("invalid settings\n")
    with Device(binary, output, 7) as device:
        system = status(device.base)["system"]
        assert system["speed"] == "default" and not system["fpu"], system
        browser(device.base, *command("status", saved("Full", "off", "off")),
                *command("forget", "Settings forgotten."))
        assert "Settings unavailable:" in device.path.read_text(), "Invalid settings were silently accepted"
    absent = output / "unavailable-storage"
    absent.write_text("This is a file, not a storage directory.\n")
    with Device(binary, output, 8, storage=absent, boot=False) as device:
        device_status = status(device.base)
        assert not device_status["storage"]["available"] and device_status["system"]["state"] == "preboot", device_status
        wait_text(device.base, "SD Card unreadable", timeout=5)
        wait_text(device.base, "The SD card cannot be read. Format it as FAT and restart the Device.", timeout=5)
        pressed = status(device.base)["system"]["screen_keys"]
        request(device.base, "input/keys?codes=28,-28", "POST")
        mac_process.until(lambda: status(device.base)["system"]["screen_keys"] > pressed, "the screen did not take Enter", 5)
        assert status(device.base)["system"]["state"] == "preboot", "Enter started a Guest without storage"
        browser(device.base, *command("status", "Storage is unavailable."), *command("uptime", "Up for "))
        try:
            request(device.base, "files?path=/")
            raise AssertionError("File explorer listed unavailable storage")
        except urllib.error.HTTPError as error:
            assert error.code == 503 and b"Storage is unavailable" in error.read(), error
    print("ok   invalid settings and unavailable storage keep recovery console reachable")
    print("ok   unavailable storage holds the Pre-boot screen with its sentence")
    print("ok   Guest disk data survived process restart and concurrent File explorer job")
    print("ok   shared Debug console commands, stdout mirror, persisted settings, recovery and defaults")


if __name__ == "__main__":
    main()
