import importlib.util
import json
import os
import re
import shutil
import sys
import time
import urllib.parse
import urllib.request
from fractions import Fraction
from pathlib import Path

import mac_process

UP, DOWN, TAB, ENTER = 103, 108, 15, 28
CTRL_ALT_DEL = (29, 56, 111, -111, -56, -29)
FAST_HZ, SLOW_HZ = 40000000, 16000000
TICKS = 36
PIT_HZ, PIT_COUNTS = 1193182, 65536
LOOP_CLOCKS = 17
ISA_HZ, ISA_BYTE_CLOCKS, CHARGED_CLOCKS = 8000000, 6, 2
COUNT_ROUNDING = 2
IMAGE_BYTES = 1024 * 1024
MANY_IMAGES = 40
LED_SAMPLES = 20
LED_PAUSE = 0.05
SPEC = importlib.util.spec_from_file_location("device_suite", Path(__file__).resolve().parent / "device-suite.py")
SUITE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(SUITE)


def ok(what):
    print(f"ok   {what}", flush=True)


class Process(mac_process.Mac):
    def __init__(self, binary, output, name, storage, floppy=None, disk=None):
        environment = {key: value for key, value in os.environ.items() if not key.startswith("ESP386_")}
        environment.update(ESP386_STORAGE=str(storage), ESP386_SETTINGS=str(output / "settings"),
                           ESP386_EMBEDDED_BIOS="1")
        if floppy is not None:
            environment["ESP386_FLOPPY"] = str(floppy)
        if disk is not None:
            environment["ESP386_DISK"] = str(disk)
        super().__init__(binary, environment, output / f"{name}.log", boot_guest=False)

    def request(self, path, method="GET"):
        message = urllib.request.Request(self.base + "api/v1/" + path, method=method)
        with urllib.request.urlopen(message, timeout=10) as reply:
            return reply.read()

    def system(self):
        return json.loads(self.request("status"))["system"]

    def text(self):
        return self.request("screen.txt").decode(errors="replace")

    def keys(self, *codes):
        self.request("input/keys?codes=" + ",".join(str(code) for code in codes), "POST")

    def press(self, *codes):
        before = self.system()["screen_keys"]
        for code in codes:
            self.keys(code, -code)
        return before

    def taken(self, before, count):
        self.wait(lambda: self.system()["screen_keys"] >= before + count, f"the screen did not take {count} keys", 5)

    def reset(self):
        self.request("guest/reset", "POST")

    def console(self, line):
        SUITE.Service(self.base.split("/")[2]).console(line)

    def choose(self, name):
        self.request("images/active?name=" + urllib.parse.quote(name), "POST")

    def logged(self):
        return self.path.read_text()

    def wait(self, test, what, seconds=30):
        try:
            return mac_process.until(test, what, seconds)
        except AssertionError as error:
            raise AssertionError(f"{error}. State {self.system()}. Screen:\n{self.text()}") from None

    def state(self, wanted, seconds=30):
        self.wait(lambda: self.system()["state"] == wanted, f"the Guest did not reach {wanted}", seconds)

    def shows(self, pattern, seconds=30):
        return self.wait(lambda: re.search(pattern, self.text(), re.MULTILINE), f"the screen never showed {pattern!r}", seconds)

    def log_line(self, pattern, after=0, seconds=30):
        return self.wait(lambda: re.search(pattern, self.logged()[after:], re.MULTILINE), f"the log never named {pattern!r}", seconds)

    def started(self, disk, after=0, seconds=5, mhz=None):
        pattern = rf"Guest: Started\n  Floppy: .*\n  HDD: +.*/{re.escape(disk)}$"
        if mhz is not None:
            speed = f"{mhz} MHz" if self.timed else "Full"
            pattern += rf"\n  CD-ROM: .*\n  RAM: +\d+ MB\n  Speed: +{speed}\n  387: +Present$"
        self.log_line(pattern, after, seconds)

    def until_running(self):
        seen = []
        keys = self.system()["screen_keys"]

        def running():
            system = self.system()
            assert system["screen_keys"] == keys, "FAIL a key reached the screen while the countdown ran"
            if not seen or seen[-1] != system["state"]:
                seen.append(system["state"])
            return system["state"] == "running"
        self.wait(running, "the countdown did not start the Guest", 10)
        return seen


def storage(folder, images, active=None):
    shutil.rmtree(folder, ignore_errors=True)
    (folder / "images").mkdir(parents=True)
    for name in images:
        with (folder / "images" / name).open("wb") as file:
            file.truncate(IMAGE_BYTES)
    if active is not None:
        (folder / "images" / ".active").write_text(active + "\n")
    return folder


def tick_clocks(hz):
    return Fraction(PIT_COUNTS * hz, PIT_HZ) - (-(-hz * ISA_BYTE_CLOCKS // ISA_HZ) - CHARGED_CLOCKS)


def loops(device):
    return int(device.shows(r"Loops in 36 BIOS ticks: (\d+) *\nReset by 1", 60).group(1))


def choices(binary, output, probe, freedos):
    media = storage(output / "storage", ["ONE.img", "TWO.img"], "TWO.img")
    with Process(binary, output, "choices", media, floppy=probe) as device:
        device.state("preboot", 5)
        device.shows(re.escape(device.base), 2)
        text = device.text()
        for wanted in ("Processor", "Clock", "Disk image", "386 with 387", "Full speed", r"ONE\.img", r"TWO\.img", "No hard disk",
                       "Starts in", "Tab next list", re.escape(device.base), r"SD Card \(\d+ GB\): \d+ [GM]B free",
                       "Firmware Mac", "Guest RAM"):
            assert re.search(wanted, text), f"FAIL the Pre-boot screen lacks {wanted!r}:\n{text}"
        for speed in ("16 MHz", "33 MHz", "40 MHz"):
            assert (speed in text) == device.timed, f"FAIL the Clock list and ESP386_SPEED_SELECTION disagree on {speed}:\n{text}"
        ok("the Pre-boot screen shows three lists, the countdown and the service facts")
        ok(f"the Clock list offers {'16, 33 and 40 MHz and Full speed' if device.timed else 'Full speed only'}")
        device.press(DOWN, TAB, UP, TAB, UP, ENTER)
        device.state("running", 5)
        clock = device.clock("40mhz")
        device.started("ONE.img", seconds=30, mhz=40)
        ok(f"Down, Tab, Up and Enter chose 386 with 387, Clock {clock} and ONE.img")
        device.shows("387 present")
        fast = loops(device)
        ok(f"the probe reports 387 present and {fast} loops in 36 BIOS ticks")
        mark = len(device.logged())
        device.keys(2, -2)
        device.state("preboot", 10)
        device.log_line(r"Guest reset\. The Pre-boot screen is shown\.", mark)
        ok("the Guest's own reset through port 64h shows the Pre-boot screen again")
        device.press(UP, TAB, UP, UP, ENTER)
        device.state("running", 5)
        device.shows("387 absent")
        slow = loops(device)
        if device.timed:
            fewer = TICKS * (tick_clocks(FAST_HZ) - tick_clocks(SLOW_HZ)) / LOOP_CLOCKS
            assert abs(fast - slow - fewer) <= COUNT_ROUNDING, f"FAIL 16 MHz counted {fast - slow} loops fewer than 40 MHz, not {float(fewer):.1f}"
            ok(f"the probe reports 387 absent and {slow} loops: {fast - slow} fewer than at 40 MHz, derived {float(fewer):.1f} "
               f"from {TICKS} ticks of {PIT_COUNTS}/{PIT_HZ} s, one ISA port write of the BIOS per tick and {LOOP_CLOCKS} clocks a loop")
        else:
            ok("the probe reports 387 absent")
        assert (media / "images" / ".active").read_text() == "ONE.img\n", "FAIL the Disk image choice was not recorded"
        mark = len(device.logged())
        device.keys(4, -4)
        device.state("preboot", 10)
        device.log_line(r"Guest reset\. The Pre-boot screen is shown\.", mark)
        assert "CPU core abort" not in device.logged()[mark:], "FAIL the triple fault stopped the Machine"
        ok("a triple fault resets the PC and shows the Pre-boot screen")
        live(device, media)
    with Process(binary, output, "restarted", media, floppy=freedos) as device:
        device.state("preboot", 5)
        system = device.system()
        assert system["speed"] == device.clock("33mhz") and system["fpu"], f"FAIL the choice did not survive a restart: {system}"
        device.wait(lambda: not device.system()["led"], "the user LED was not off at the Pre-boot screen", 5)
        assert device.system()["accesses"] == 0, "FAIL the user LED counted access before the Guest ran"
        ok("the user LED is off and has counted no access at the Pre-boot screen")
        mark = len(device.logged())
        device.press(ENTER)
        device.started("TWO.img", mark, 30, mhz=33)
        ok("the choice of Processor, Clock and Disk image survives a process restart")
        led(device)
        device.shows("FreeDOS", 5)
        mark = len(device.logged())
        device.keys(*CTRL_ALT_DEL)
        device.state("preboot", 30)
        device.log_line(r"Guest reset\. The Pre-boot screen is shown\.", mark)
        ok("Ctrl+Alt+Del in FreeDOS shows the Pre-boot screen again")
        countdown(device)


def live(device, media):
    device.console("speed 33mhz")
    device.console("387 on")
    device.choose("TWO.img")
    device.wait(lambda: not device.system()["counting"], "an outside change did not stop the countdown", 5)
    mark = len(device.logged())
    device.press(ENTER)
    device.started("TWO.img", mark, 5, mhz=33)
    assert "speed=33mhz" in (media.parent / "settings").read_text().splitlines(), "FAIL the start changed the saved speed"
    ok(f"387 from the Debug console and the Active image from the Service interface win on the screen, "
       f"and the saved speed 33mhz is {'used' if device.timed else 'ignored and kept'}")
    device.reset()
    device.state("preboot", 5)
    device.taken(device.press(TAB), 1)
    (media / "images" / "NEW.img").write_bytes(b"")
    device.shows(r"NEW\.img", 5)
    device.taken(device.press(TAB, UP, UP), 3)
    (media / "images" / "NEW.img").unlink()
    device.taken(device.press(ENTER), 1)
    device.shows(re.escape("Disk image NEW.img is gone."), 5)
    assert device.system()["state"] == "preboot", "FAIL Enter started a deleted Disk image"
    assert (media / "images" / ".active").read_text() == "TWO.img\n", "FAIL a deleted Disk image was recorded"
    ok("an added image shows, and a chosen image deleted before Enter is refused and not recorded")
    mark = len(device.logged())
    device.press(UP, ENTER)
    device.started("TWO.img", mark)
    device.reset()
    device.state("preboot", 5)
    (media / "images").chmod(0o555)
    try:
        device.taken(device.press(TAB, TAB, UP, ENTER), 4)
        device.shows(re.escape("The choice could not be saved. Enter starts the Guest anyway."), 5)
        assert device.system()["state"] == "preboot", "FAIL the Guest started without saying the save failed"
        mark = len(device.logged())
        device.press(ENTER)
        device.started("ONE.img", mark)
    finally:
        (media / "images").chmod(0o755)
    assert (media / "images" / ".active").read_text() == "TWO.img\n", "FAIL the failed save changed the record"
    ok("a failed save says so on the screen, and a second Enter starts the Guest with the choice")


def led(device):
    device.shows(r"proceed \[Y,N\]\?", 120)

    def steady():
        window = []
        for _ in range(LED_SAMPLES):
            system = device.system()
            window.append((system["led"], system["accesses"]))
            time.sleep(LED_PAUSE)
        return window[0][1] if window == [(False, window[0][1])] * LED_SAMPLES else None
    accesses = device.wait(steady, "the user LED did not settle off with a fixed access count while FreeDOS waits", 10)
    assert accesses > 0, "FAIL the user LED saw no storage access while FreeDOS booted"
    ok(f"the user LED saw {accesses} ticks of storage access while FreeDOS booted, then stays off with the count fixed "
       f"in {LED_SAMPLES} samples while FreeDOS waits")


def countdown(device):
    device.console("countdown 1")
    device.wait(lambda: device.system()["countdown"] == 1, "the countdown setting did not apply", 5)
    device.press(ENTER)
    device.state("running", 5)
    device.reset()
    device.state("preboot", 5)
    seen = device.until_running()
    ok(f"the countdown starts the Guest by itself, states {' then '.join(seen)}")
    device.reset()
    device.state("preboot", 5)
    device.taken(device.press(TAB), 1)
    device.wait(lambda: not device.system()["counting"], "a fresh key did not stop the countdown", 5)
    device.shows("Enter starts", 5)
    ok("a fresh key stops the countdown")
    device.press(ENTER)
    device.state("running", 5)
    device.keys(30)
    device.reset()
    device.state("preboot", 5)
    device.keys(-30)
    seen = device.until_running()
    ok(f"a release of a key held before the screen does not stop the countdown, states {' then '.join(seen)}")
    device.console("preboot off")
    device.wait(lambda: not device.system()["preboot"], "the skip setting did not apply", 5)
    mark = len(device.logged())
    device.reset()
    device.log_line(r"Guest reset\. The Pre-boot screen is skipped\.\nGuest: Started", mark, 5)
    device.state("running", 5)
    ok("preboot off skips the Pre-boot screen")


def many(binary, output):
    names = [f"DISK{index:02d}.img" for index in range(MANY_IMAGES)]
    media = storage(output / "storage-many", names, names[-1])
    with Process(binary, output, "many", media) as device:
        device.state("preboot", 5)
        device.shows(re.escape(f"Disk image (32 of {MANY_IMAGES} shown)"), 5)
        device.shows(re.escape(names[-1]), 5)
        assert "is gone" not in device.text(), "FAIL a present Disk image is called gone"
        mark = len(device.logged())
        device.press(ENTER)
        device.started(names[-1], mark)
        assert (media / "images" / ".active").read_text() == names[-1] + "\n", "FAIL the stored choice was cleared"
        ok(f"image {MANY_IMAGES} of {MANY_IMAGES} stays chosen, and the heading says 32 of {MANY_IMAGES} are shown")


def sentences(binary, output):
    cases = [
        ("no-image", storage(output / "storage-none", []), None, "There is no Disk image. The Guest starts without a hard disk."),
        ("gone", storage(output / "storage-gone", ["ONE.img"], "GONE.img"), None,
         "Disk image GONE.img is gone. The Guest starts without a hard disk."),
        ("absent", output / "storage-absent" / "card", None, "Insert an SD card."),
        ("unreadable", output / "storage-file", None, "The SD card cannot be read. Format it as FAT and restart the Device."),
        ("fixed", storage(output / "storage-fixed", ["ONE.img"]), output / "storage-fixed" / "images" / "ONE.img",
         "ESP386_DISK fixes the Disk image of this Mac process."),
    ]
    shutil.rmtree(output / "storage-absent", ignore_errors=True)
    (output / "storage-file").write_bytes(b"")
    for name, media, disk, sentence in cases:
        with Process(binary, output, f"sentence-{name}", media, disk=disk) as device:
            device.state("preboot", 5)
            device.shows(re.escape(sentence), 5)
            if name in ("absent", "unreadable"):
                device.taken(device.press(ENTER), 1)
                assert device.system()["state"] == "preboot", f"FAIL Enter started a Guest without storage ({name})"
                assert ("No SD Card" if name == "absent" else "SD Card unreadable") in device.text()
            ok(f"{name}: {sentence}")
            if name == "absent":
                (media / "images").mkdir(parents=True)
                device.shows("Enter starts", 5)
                device.shows(re.escape("There is no Disk image."), 5)
                device.press(ENTER)
                device.state("running", 5)
                ok("absent: a card inserted while the screen is up makes it usable without a restart")
    (output / "settings").write_text("speed=default\nfpu=0\nsafe=1\npreboot=1\ncountdown=5\n")
    with Process(binary, output, "sentence-safe", storage(output / "storage-safe", [])) as device:
        assert device.system()["name"] == "recovery", "FAIL safe on started the Guest"
        device.shows(re.escape("Safe mode is on. Type safe off in the Debug console and restart."), 5)
        frame = json.loads(device.request("screen/probe?spots=0,0,720,400"))
        assert (frame["width"], frame["height"]) == (720, 400) and any(frame["spots"][0]), frame
        ok("safe on: the recovery screen names safe mode")
    (output / "settings").unlink()


def main():
    binary, output, probe, freedos = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3]), Path(sys.argv[4])
    output.mkdir(parents=True, exist_ok=True)
    (output / "settings").unlink(missing_ok=True)
    shutil.copyfile(probe, output / "probe.img")
    shutil.copyfile(freedos, output / "freedos.img")
    choices(binary, output, output / "probe.img", output / "freedos.img")
    (output / "settings").unlink(missing_ok=True)
    many(binary, output)
    sentences(binary, output)


if __name__ == "__main__":
    main()
