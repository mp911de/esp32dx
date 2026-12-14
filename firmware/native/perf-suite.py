#!/usr/bin/env python3
import argparse
import importlib.util
import json
import re
import signal
import subprocess
import sys
import time
import urllib.parse
from pathlib import Path

HERE = Path(__file__).resolve().parent
EXPECTATIONS = HERE / "perf-expectations.json"
EDX = HERE.parent.parent / "edx" / "edx"
REMOTE = "/perf.img"
PAUSE = 0.25
STRETCH_MS = 1000
DOWN, ENTER = 108, 28
MENU = "A quick explanation of what you can use TOPBENCH for"
BENCHMARKING = "Benchmark your machine realtime"
REALTIME = "Continuously benchmarks your system"
RESULT = re.compile(r"SCORE: +(\d+)[\s\S]*most closely matches")


def load(name, file):
    specification = importlib.util.spec_from_file_location(name, HERE / file)
    module = importlib.util.module_from_spec(specification)
    specification.loader.exec_module(module)
    return module


sys.dont_write_bytecode = True
SUITE = load("device_suite", "device-suite.py")
FAT = load("net_fat", "net-fat.py")


class Failed(Exception):
    pass


def ok(what):
    print(f"ok   {what}", flush=True)


def local_version(image):
    return FAT.Fat(image.read_bytes()).read("VERSION").decode("ascii").strip()


class Perf:
    def __init__(self, service, target, frames, step_seconds):
        self.service = service
        self.target = target
        self.frames = frames
        self.step_seconds = step_seconds
        self.captured = 0
        self.text = ""

    def media(self, path):
        command = ["mount", path, "--fork", "--read-write"] if path else ["eject"]
        done = subprocess.run([sys.executable, "-B", str(EDX), "--target", self.target, "--json", "floppy", *command],
                              capture_output=True, text=True)
        if done.returncode != 0:
            raise Failed(f"edx floppy {' '.join(command)} failed: {done.stdout.strip()} {done.stderr.strip()}")

    def remote_version(self):
        query = "image=" + urllib.parse.quote(REMOTE) + "&path=" + urllib.parse.quote("/VERSION")
        try:
            return self.service.request("image/content?" + query).decode("ascii", errors="replace").strip()
        except SUITE.Unanswered as error:
            if " answered 4" in str(error):
                return None
            raise

    def image(self, image):
        wanted = local_version(image)
        found = self.remote_version()
        if found == wanted:
            ok(f"{REMOTE} on the storage holds {wanted}, upload skipped")
            return
        self.service.upload(REMOTE, image)
        now = self.remote_version()
        if now != wanted:
            raise Failed(f"{REMOTE} holds {now!r} after the upload, expected {wanted!r}")
        ok(f"uploaded {REMOTE} with {wanted}, the storage held {found or 'no image'}")

    def system(self):
        return self.service.status()

    def running(self):
        system = self.system()["system"]
        return system if system["state"] == "running" else None

    def until(self, test, what):
        started = time.monotonic()
        while True:
            value = test()
            if value:
                return value
            if time.monotonic() - started > self.step_seconds:
                raise Failed(f"{what} within {self.step_seconds} s")
            self.service.renew()
            time.sleep(PAUSE)

    def screen(self):
        self.text = self.service.text()
        return self.text

    def shows(self, text):
        self.until(lambda: text in self.screen(), f"the screen did not show {text!r}")
        ok(f"the screen shows {text!r}")

    def press(self, code):
        self.service.keys([code, -code])

    def capture(self, name):
        self.captured += 1
        picture = self.frames / f"{self.captured:02}-{name}.jpg"
        picture.write_bytes(self.service.request("screen.jpg"))
        picture.with_suffix(".txt").write_text(self.screen())
        subprocess.run(["djpeg", "-pnm", "-outfile", str(picture.with_suffix(".ppm")), str(picture)], check=True)

    def start(self, speed):
        self.service.console(f"speed {speed}")
        self.service.request("guest/reset", "POST")
        self.until(lambda: SUITE.dig(self.system(), "system.state") == "preboot", "the Pre-boot screen did not appear")
        self.press(ENTER)
        system = self.until(self.running, "the Guest did not start")
        source = SUITE.dig(system, "floppy.source")
        if system["speed"] != speed or "clock" not in system or source != REMOTE:
            raise Failed(f"the Guest runs at {system['speed']} with clock {system.get('clock')} and drive A: {source}, "
                         f"expected {speed}, a clock count and {REMOTE}")
        ok(f"the Guest runs at {speed} from drive A: {REMOTE}")

    def sample(self, previous):
        status = self.system()
        system = status["system"]
        taken = {"uptime_ms": status["uptime_ms"], "clock": system["clock"]}
        if system["state"] != "running":
            raise Failed(f"the Guest left the running state during the measurement: {system['state']}")
        if previous and (taken["clock"] < previous["clock"] or taken["uptime_ms"] < previous["uptime_ms"]):
            raise Failed(f"the clock or the uptime went back during the measurement: {previous} then {taken}")
        return taken

    def measure(self, window_seconds):
        samples = [self.sample(None)]
        while samples[-1]["uptime_ms"] - samples[0]["uptime_ms"] < window_seconds * 1000:
            time.sleep(PAUSE)
            samples.append(self.sample(samples[-1]))
        stretches = []
        mark = samples[0]
        for sample in samples[1:]:
            if sample["uptime_ms"] - mark["uptime_ms"] >= STRETCH_MS:
                stretches.append(rate(mark, sample))
                mark = sample
        return rate(samples[0], samples[-1]), samples, stretches


def rate(first, last):
    return (last["clock"] - first["clock"]) / (last["uptime_ms"] - first["uptime_ms"]) / 1000


def benchmark(perf, image, speed, expected, window_seconds, output):
    perf.media(None)
    perf.image(image)
    perf.media(REMOTE)
    perf.start(speed)
    perf.shows(MENU)
    perf.capture("menu")
    perf.press(DOWN)
    perf.shows(BENCHMARKING)
    perf.press(ENTER)
    perf.shows(REALTIME)
    perf.press(ENTER)
    perf.until(lambda: RESULT.search(perf.screen()), "TopBench showed no score and no matching system")
    perf.capture("benchmark-start")
    ok(f"TopBench benchmarks the system: score {RESULT.search(perf.text).group(1)}")
    mhz, samples, stretches = perf.measure(window_seconds)
    perf.capture("benchmark-end")
    score = RESULT.search(perf.text)
    if not score:
        raise Failed("TopBench stopped showing its score during the measurement")
    seconds = (samples[-1]["uptime_ms"] - samples[0]["uptime_ms"]) / 1000
    result = {"speed": speed, "mhz": round(mhz, 3), "low_mhz": expected["low_mhz"], "high_mhz": expected["high_mhz"],
              "seconds": seconds, "score": int(score.group(1)), "samples": samples,
              "stretches_mhz": [round(value, 3) for value in stretches]}
    (output / "result.json").write_text(json.dumps(result, indent=1) + "\n")
    spread = f", 1 s stretches {min(stretches):.2f} to {max(stretches):.2f} MHz" if stretches else ""
    line = f"guest clock {mhz:.2f} MHz over {seconds:.1f} s{spread}, expected {expected['low_mhz']} to {expected['high_mhz']} MHz, TopBench score {score.group(1)}"
    if not expected["low_mhz"] <= mhz <= expected["high_mhz"]:
        raise Failed(line)
    ok(line)


def run(arguments):
    table = json.loads(EXPECTATIONS.read_text())
    expected = table["speeds"].get(arguments.speed)
    if expected is None:
        print(f"FAIL no range for the speed {arguments.speed} in {EXPECTATIONS.name}: {', '.join(table['speeds'])}")
        return 2
    frames = arguments.output / "frames"
    frames.mkdir(parents=True, exist_ok=True)
    device = None
    if arguments.mac:
        device = SUITE.MacDevice(arguments.mac, arguments.output / "storage", arguments.output / "device.log", {})
        device.start()
        target = device.target
    else:
        target = arguments.target
    service = SUITE.Service(target)
    perf = Perf(service, target, frames, table["step_seconds"])
    before = None
    result = 1
    try:
        before = SUITE.dig(service.status(), "system.speed")
        benchmark(perf, arguments.image, arguments.speed, expected, table["window_seconds"], arguments.output)
        result = 0
    except (Failed, SUITE.Unanswered) as error:
        print(f"FAIL {error}")
        (arguments.output / "screen.txt").write_text(perf.text)
        print(f"Screen: {arguments.output / 'screen.txt'}")
    finally:
        try:
            perf.media(None)
            if before and before != arguments.speed:
                service.console(f"speed {before}")
        except SUITE.Unanswered as error:
            print(f"The floppy or the speed {before} was not restored: {error}")
        if device:
            device.stop()
    return result


def main():
    signal.signal(signal.SIGTERM, lambda number, frame: sys.exit(128 + number))
    parser = argparse.ArgumentParser(description="Guest clock rate during TopBench, measured through the Service interface")
    parser.add_argument("--speed", required=True)
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    where = parser.add_mutually_exclusive_group(required=True)
    where.add_argument("--target")
    where.add_argument("--mac", type=Path)
    return run(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
