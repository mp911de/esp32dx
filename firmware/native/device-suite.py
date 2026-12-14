#!/usr/bin/env python3
import argparse
import base64
import hashlib
import importlib.util
import json
import math
import os
import re
import signal
import socket
import struct
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parent
DATA = HERE / "device-conditions.json"
TIES = HERE / "device-probes.sha256"
SMALLEST_PICTURE = (640, 400)
SAMPLE_PAUSE = 0.25
KEY_RENEW_SECONDS = 5
REQUEST_SECONDS = 10
UPLOAD_BYTES_PER_SECOND = 200_000
TYPE_CHUNK = 8

GERMAN = {"y": 44, "Y": 300, "z": 21, "Z": 277, "\\": 524, ":": 308, "-": 53, "/": 264, "=": 267, ">": 342, "<": 86, "_": 309, "?": 268}
ROWS = (("1234567890", 2), ("qwertyuiop", 16), ("asdfghjkl", 30), ("zxcvbnm", 44))
PLAIN = {"\r": 28, "\n": 28, " ": 57, ".": 52, ",": 51}


def load_data():
    return json.loads(DATA.read_text())


def key_codes(text):
    codes = []
    for character in text:
        code = GERMAN.get(character) or PLAIN.get(character)
        if code is None:
            lower = character.lower()
            code = next((start + row.index(lower) for row, start in ROWS if lower in row), None)
            if code is None:
                raise ValueError(f"No key types {character!r}")
            code += 256 if character != lower else 0
        modifier = 42 if code & 256 else 100 if code & 512 else 0
        plain = code & 255
        codes += ([modifier] if modifier else []) + [plain, -plain] + ([-modifier] if modifier else [])
    return codes


class Unanswered(Exception):
    pass


class Service:
    def __init__(self, target):
        host, _, port = target.partition(":")
        self.host, self.port = host, int(port or 80)
        self.base = f"http://{self.host}:{self.port}/api/v1/"
        self.held = set()
        self.posted = 0.0

    def request(self, path, method="GET", data=None, timeout=REQUEST_SECONDS):
        message = urllib.request.Request(self.base + path, data=data, method=method)
        try:
            with urllib.request.urlopen(message, timeout=timeout) as reply:
                return reply.read()
        except urllib.error.HTTPError as error:
            raise Unanswered(f"{method} {path} answered {error.code}: {error.read().decode(errors='replace').strip()}") from None
        except (OSError, urllib.error.URLError) as error:
            raise Unanswered(f"{method} {path} got no answer: {error}") from None

    def status(self):
        return json.loads(self.request("status"))

    def text(self):
        return self.request("screen.txt").decode("utf-8", errors="replace")

    def probe(self, rectangles):
        query = ",".join(str(value) for rectangle in rectangles for value in rectangle)
        reply = json.loads(self.request("screen/probe?spots=" + query))
        return (reply["width"], reply["height"]), [tuple(rgb) for rgb in reply["spots"]]

    def picture_size(self):
        return self.probe([(0, 0, 1, 1)])[0]

    def keys(self, codes):
        for start in range(0, len(codes), 64):
            self.request("input/keys?codes=" + ",".join(str(code) for code in codes[start:start + 64]), "POST")
        for code in codes:
            (self.held.add if code > 0 else self.held.discard)(abs(code))
        self.posted = time.monotonic()

    def renew(self):
        if self.held and time.monotonic() - self.posted > KEY_RENEW_SECONDS:
            self.keys(sorted(self.held))

    def mouse(self, dx, dy, wheel, buttons):
        self.request(f"input/mouse?dx={dx}&dy={dy}&wheel={wheel}&buttons={buttons}", "POST")

    def upload(self, path, source):
        data = Path(source).read_bytes()
        self.request("files/content?path=" + urllib.parse.quote(path), "PUT", data, REQUEST_SECONDS + len(data) / UPLOAD_BYTES_PER_SECOND)

    def socket(self, path):
        connection = socket.create_connection((self.host, self.port), timeout=REQUEST_SECONDS)
        key = base64.b64encode(os.urandom(16)).decode()
        connection.sendall((f"GET /api/v1/{path} HTTP/1.1\r\nHost: {self.host}:{self.port}\r\nUpgrade: websocket\r\n"
                            f"Connection: Upgrade\r\nSec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())
        head = b""
        while b"\r\n\r\n" not in head:
            chunk = connection.recv(1)
            if not chunk:
                raise Unanswered(f"{path} closed during the handshake")
            head += chunk
        if b" 101 " not in head.split(b"\r\n", 1)[0]:
            raise Unanswered(f"{path} refused the WebSocket: {head.splitlines()[0]!r}")
        return connection

    def console(self, line):
        try:
            with self.socket("console") as connection:
                payload = line.encode()
                mask = os.urandom(4)
                connection.sendall(bytes([0x81, 0x80 | len(payload)]) + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(payload)))
                connection.sendall(bytes([0x88, 0x80]) + os.urandom(4))
        except OSError as error:
            raise Unanswered(f"console got no answer: {error}") from None

    def console_log(self, quiet=0.5):
        log = b""
        try:
            with self.socket("console") as connection:
                connection.settimeout(quiet)
                buffer = b""
                while True:
                    try:
                        chunk = connection.recv(65536)
                    except TimeoutError:
                        break
                    if not chunk:
                        break
                    buffer += chunk
                    while len(buffer) >= 2:
                        length, start = buffer[1] & 127, 2
                        if length == 126:
                            length, start = struct.unpack(">H", buffer[2:4])[0], 4
                        elif length == 127:
                            length, start = struct.unpack(">Q", buffer[2:10])[0], 10
                        if len(buffer) < start + length:
                            break
                        log += buffer[start:start + length]
                        buffer = buffer[start + length:]
        except (OSError, Unanswered) as error:
            return f"(console log unavailable: {error})"
        return log.decode("utf-8", errors="replace")


def dig(value, path):
    for part in path.split("."):
        value = value.get(part) if isinstance(value, dict) else None
    return value


def colour(text):
    return tuple(int(text[index:index + 2], 16) for index in (1, 3, 5))


def hex_colour(rgb):
    return "#{:02x}{:02x}{:02x}".format(*rgb)


class Conditions:
    def __init__(self, data):
        self.data = data
        self.size = data["probe"]["size"]
        self.tolerance = data["probe"]["tolerance"]
        self.all = data["conditions"]

    def rectangles(self, name):
        rectangles = []
        for spot in self.all[name].get("spots", []):
            x, y = spot["at"]
            width, height = spot.get("area", (self.size, self.size))
            rectangles.append((x - width // 2, y - height // 2, width, height))
        return rectangles

    def check(self, name, observed):
        condition = self.all[name]
        results = []
        if "picture" in condition:
            expected = tuple(condition["picture"])
            results.append(("picture size", "{}x{}".format(*expected), "{}x{}".format(*observed["size"]) if observed.get("size") else "none",
                            observed.get("size") == expected))
        for pattern in condition.get("text", []):
            found = observed.get("text") is not None and re.search(pattern, observed["text"], re.MULTILINE) is not None
            results.append(("text", pattern, "present" if found else "absent", found))
        for pattern in condition.get("no_text", []):
            found = observed.get("text") is not None and re.search(pattern, observed["text"], re.MULTILINE) is not None
            results.append(("no text", pattern, "present" if found else "absent", observed.get("text") is not None and not found))
        for path, expected in condition.get("status", {}).items():
            if "status" in observed:
                measured = dig(observed["status"], path)
                results.append((f"status {path}", expected, measured, measured == expected))
        means = observed.get("spots", {}).get(name)
        for index, spot in enumerate(condition.get("spots", [])):
            expected = colour(spot["colour"])
            measured = means[index] if means else None
            distance = max(abs(a - b) for a, b in zip(expected, measured)) if measured else None
            results.append((f"spot {spot['at'][0]},{spot['at'][1]}", spot["colour"],
                            f"{hex_colour(measured)} off {distance}" if measured else "unreadable",
                            measured is not None and distance <= spot.get("tolerance", self.tolerance)))
        return results


def observe(service, conditions, names):
    observed = {"time": time.monotonic(), "spots": {}}
    try:
        observed["status"] = service.status()
        observed["text"] = service.text()
        observed["size"] = service.picture_size()
        for name in names:
            rectangles = conditions.rectangles(name)
            picture = conditions.all[name].get("picture")
            if rectangles and (not picture or tuple(picture) == observed["size"]):
                observed["size"], observed["spots"][name] = service.probe(rectangles)
    except Unanswered as error:
        observed["error"] = str(error)
    except (ValueError, KeyError) as error:
        observed["error"] = f"unreadable answer: {error}"
    return observed


def passed(results):
    return bool(results) and all(result[3] for result in results)


class Failure(Exception):
    def __init__(self, reason, details):
        super().__init__(reason)
        self.details = details


class Run:
    def __init__(self, service, data, media, bundle, device=None, deadline_factor=None):
        self.service = service
        self.conditions = Conditions(data)
        self.data = data
        self.media = media
        self.bundle = bundle
        self.device = device
        self.factor = deadline_factor or data["deadline"]["factor"]
        self.done = []
        self.timings = []
        self.history = []
        self.uptime = None
        self.pictures = []

    def deadline(self, step):
        return max(self.data["deadline"]["minimum"], math.ceil(self.factor * step["took"]))

    def act(self, action):
        kind, value = next(iter(action.items()))
        if kind == "type":
            self.type(value)
        elif kind == "keys":
            self.press([int(code) for code in str(value).split(",")])
        elif kind == "mouse":
            self.service.mouse(*value)
        elif kind == "console":
            self.service.console(value)
        elif kind == "upload":
            self.service.upload(value["to"], self.media[value["from"]])
        elif kind == "make image":
            self.service.request(f"images?name={value['name']}&size_mb={value['size_mb']}", "POST")
        elif kind == "select image":
            self.service.request("images/active?name=" + urllib.parse.quote(value), "POST")
        elif kind == "floppy":
            self.service.request("guest/media?drive=floppy" + ("&path=" + urllib.parse.quote(value) if value else ""), "POST")
        elif kind == "cdrom":
            self.service.request("guest/media?drive=cdrom" + ("&path=" + urllib.parse.quote(value) if value else ""), "POST")
        elif kind == "request":
            body = value.get("body")
            self.service.request(value["path"], value["method"], body.encode() if body is not None else None)
        elif kind == "reset":
            self.service.request("guest/reset", "POST")
        elif kind == "reboot":
            self.service.console("reboot")
            self.uptime = None
            if self.device:
                self.device.rebooted()
        elif kind == "pause firmware":
            if not self.device:
                raise Failure("pause firmware needs the Mac process", {})
            self.device.pause()
        else:
            raise ValueError(f"Unknown action {kind}")

    def press(self, codes):
        pending = []
        for code in codes:
            if code < 0 and -code in pending:
                self.service.keys(pending)
                pending = []
                time.sleep(self.data["probe"]["press_seconds"])
            pending.append(code)
        self.service.keys(pending)

    def type(self, value):
        lines = value.split("\r")
        for number, line in enumerate(lines):
            for end in range(0, len(line), TYPE_CHUNK):
                self.service.keys(key_codes(line[end:end + TYPE_CHUNK]))
                self.echoed(line[:end + TYPE_CHUNK])
            if number < len(lines) - 1:
                self.service.keys(key_codes("\r"))

    def echoed(self, typed):
        started = time.monotonic()
        while True:
            text = self.service.text()
            rows = [row.rstrip() for row in text.splitlines() if row.strip()]
            if not text.strip() or (rows and rows[-1].endswith(typed.rstrip())):
                return
            self.history.append({"time": time.monotonic(), "text": text, "spots": {}})
            if time.monotonic() - started > self.data["probe"]["echo_seconds"]:
                raise Failure(f"the Guest did not echo the typed keys {typed!r} within {self.data['probe']['echo_seconds']} s", {})
            time.sleep(SAMPLE_PAUSE)

    def final(self, name):
        return [other for other, condition in self.conditions.all.items() if condition.get("final") and other != name]

    def holding(self, names):
        observed = observe(self.service, self.conditions, names)
        return set() if "error" in observed else {other for other in names if passed(self.conditions.check(other, observed))}

    def wait(self, name, within, settle, step=None, stale=frozenset()):
        started = time.monotonic()
        repeated = started
        held = 0
        final = self.final(name)
        stale = set(stale)
        while True:
            observed = observe(self.service, self.conditions, [name] + final)
            self.history.append(observed)
            self.history = self.history[-400:]
            results = self.conditions.check(name, observed) if "error" not in observed else []
            uptime = dig(observed.get("status", {}), "uptime_ms")
            if uptime is not None and self.uptime is not None and uptime < self.uptime:
                raise Failure("the firmware restarted without being asked", {"observed": observed, "results": results})
            self.uptime = uptime if uptime is not None else self.uptime
            reached = [other for other in final if "error" not in observed and passed(self.conditions.check(other, observed))]
            stale &= set(reached)
            reached = [other for other in reached if other not in stale]
            if reached:
                raise Failure(f"{name} cannot follow, the Guest reached the final bad state {', '.join(reached)}", {"observed": observed, "results": results})
            held = held + 1 if passed(results) else 0
            if held >= settle:
                return time.monotonic() - started
            if held == 0 and step and step.get("repeat") and time.monotonic() - repeated > step["repeat"]:
                repeated = time.monotonic()
                for action in step["do"]:
                    self.act(action)
            self.service.renew()
            if time.monotonic() - started > within:
                raise Failure(f"{name} did not hold within {within} s", {"observed": observed, "results": results})
            time.sleep(SAMPLE_PAUSE)

    def scenario(self, steps):
        for number, step in enumerate(steps, 1):
            within = self.deadline(step)
            try:
                stale = self.holding(self.final(step["wait"]))
                for action in step.get("do", []):
                    try:
                        self.act(action)
                    except Unanswered as error:
                        raise Failure(str(error), {}) from None
                took = self.wait(step["wait"], within, step.get("settle", self.data["probe"]["settle"]), step, stale)
            except Failure as failure:
                failure.step = (number, step, within)
                raise
            self.timings.append((step["wait"], took, within))
            self.evidence(number, step["wait"])
            self.done.append(f"{number:2} {step['wait']:24} held after {took:6.1f} s of {within} s")
            print(f"ok   {self.done[-1]}", flush=True)

    def evidence(self, number, name):
        folder = self.bundle.parent / "steps"
        folder.mkdir(parents=True, exist_ok=True)
        picture = folder / f"{number:02}-{name}.jpg"
        try:
            picture.write_bytes(self.service.request("screen.jpg"))
            latest = observe(self.service, self.conditions, [name])
        except Unanswered:
            return
        self.pictures.append((picture, name, latest))

    def sheet(self, path):
        columns, width, height = 4, 640, 480
        rows = (len(self.pictures) + columns - 1) // columns
        parts = [f"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 {columns * width} {rows * (height + 24)}' width='{columns * 320}'>",
                 "<rect width='100%' height='100%' fill='#404040'/>"]
        for index, (picture, name, latest) in enumerate(self.pictures):
            x, y = index % columns * width, index // columns * (height + 24)
            size = latest.get("size") or (width, height)
            parts.append(f"<g transform='translate({x},{y})'><text x='4' y='18' font-size='16' fill='white'>{picture.stem}</text>"
                         f"<g transform='translate(0,24)'><image href='{picture.resolve().as_uri()}' width='{size[0]}' height='{size[1]}'/>")
            results = [result for result in self.conditions.check(name, latest) if result[0].startswith("spot")]
            for (sx, sy, sw, sh), result in zip(self.conditions.rectangles(name), results):
                parts.append(f"<rect x='{sx - 1}' y='{sy - 1}' width='{sw + 2}' height='{sh + 2}' fill='none' "
                             f"stroke='{'lime' if result[3] else 'red'}' stroke-width='2'/>")
            parts.append("</g></g>")
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("\n".join(parts + ["</svg>"]) + "\n")
        print(f"Proof: {path} ({len(self.pictures)} steps, spots drawn)")

    def classify(self):
        latest = observe(self.service, self.conditions, list(self.conditions.all))
        matches = []
        nearest = []
        for name, condition in self.conditions.all.items():
            results = self.conditions.check(name, latest)
            if "error" in latest or not (condition.get("bad") or {"picture", "text", "spots"} & set(condition)):
                continue
            if passed(results):
                matches.append(name)
            elif not condition.get("picture") or tuple(condition["picture"]) == latest.get("size"):
                nearest.append((sum(result[3] for result in results) / max(1, len(results)), name))
        still = self.still()
        if "error" in latest:
            where = f"the Service interface does not answer: {latest['error']}"
        elif matches:
            kinds = [name for name in matches if self.conditions.all[name].get("bad")]
            where = ("known bad state " + ", ".join(kinds)) if kinds else ("state " + ", ".join(matches))
        else:
            share, name = max(nearest) if nearest else (0, "none")
            where = f"no known state, nearest {name} with {share:.0%} of its matchers"
        if still is not None and "error" not in latest:
            where += f"; picture and screen text unchanged for {still:.0f} s while input was sent (guest-hung)"
        return where, latest, matches

    def still(self):
        if len(self.history) < 2:
            return None
        last = self.history[-1]
        unchanged = None
        for observed in reversed(self.history[:-1]):
            if observed.get("text") != last.get("text") or observed.get("spots") != last.get("spots") or "error" in observed:
                break
            unchanged = last["time"] - observed["time"]
        return unchanged if unchanged and unchanged >= self.data["probe"]["still_seconds"] else None

    def write_bundle(self, failure):
        where, latest, matches = self.classify()
        self.bundle.mkdir(parents=True, exist_ok=True)
        number, step, _ = getattr(failure, "step", (0, {"wait": "setup"}, 0))
        details = failure.details
        observed = details.get("observed", latest)
        lines = [f"FAILED at step {number}: {failure}", f"Where the Guest is: {where}", "",
                 f"Expected {step['wait']}: {self.conditions.all.get(step['wait'], {}).get('about', '')}",
                 f"{'matcher':22} {'expected':34} {'measured':24} result"]
        for matcher, expected, measured, ok in details.get("results", []):
            lines.append(f"{matcher:22} {str(expected)[:34]:34} {str(measured)[:24]:24} {'ok' if ok else 'MISS'}")
        lines += ["", "Steps done:"] + self.done
        (self.bundle / "failure.txt").write_text("\n".join(lines) + "\n")
        seen = next((sample for sample in [latest, observed] + self.history[::-1] if "text" in sample), None)
        (self.bundle / "screen.txt").write_text(seen["text"] if seen and seen is latest else
                                                f"(the Service did not answer now: {latest.get('error')}; last text seen before)\n{seen['text'] if seen else ''}")
        known = next((sample for sample in [latest, observed] + self.history[::-1] if "status" in sample), {})
        (self.bundle / "status.json").write_text(json.dumps(known.get("status"), indent=1) + "\n")
        (self.bundle / "console.log").write_text(self.service.console_log())
        names = [step["wait"]] + matches
        try:
            (self.bundle / "screen.jpg").write_bytes(self.service.request("screen.jpg"))
            (self.bundle / "screen.svg").write_text(self.overlay(names, latest))
        except Unanswered as error:
            (self.bundle / "screen.svg").write_text(f"<svg xmlns='http://www.w3.org/2000/svg'><text y='20'>{error}</text></svg>\n")
        print("\n".join(lines[:2]))
        print(f"Bundle: {self.bundle}")
        return where

    def overlay(self, names, latest):
        width, height = latest.get("size") or (640, 480)
        parts = [f"<svg xmlns='http://www.w3.org/2000/svg' width='{width * 2}' height='{height * 2}' viewBox='0 0 {width} {height}'>",
                 f"<image href='screen.jpg' width='{width}' height='{height}'/>"]
        for name in dict.fromkeys(names):
            results = [result for result in self.conditions.check(name, latest) if result[0].startswith("spot")]
            for (x, y, w, h), result in zip(self.conditions.rectangles(name), results):
                stroke = "lime" if result[3] else "red"
                parts.append(f"<rect x='{x - 1}' y='{y - 1}' width='{w + 2}' height='{h + 2}' fill='none' stroke='{stroke}' stroke-width='1'>"
                             f"<title>{name}: expected {result[1]}, measured {result[2]}</title></rect>")
                parts.append(f"<text x='{x + w + 2}' y='{y + h}' font-size='7' fill='{stroke}' stroke='black' stroke-width='0.2'>{name}</text>")
        return "\n".join(parts + ["</svg>"]) + "\n"


def load_mac_process():
    specification = importlib.util.spec_from_file_location("mac_process", HERE / "mac_process.py")
    module = importlib.util.module_from_spec(specification)
    specification.loader.exec_module(module)
    return module


class MacDevice:
    def __init__(self, binary, storage, log, environment):
        self.binary, self.log = binary, log
        self.environment = dict(os.environ, ESP386_PORT="0", ESP386_STORAGE=str(storage), ESP386_EMBEDDED_BIOS="1", **environment)
        self.mac = load_mac_process()
        self.process = None
        self.target = None
        self.paused = False

    def start(self):
        self.process, log, base = self.mac.start(self.binary, self.environment, self.log)
        log.close()
        address = urllib.parse.urlparse(base)
        self.target = address.netloc
        self.environment["ESP386_PORT"] = str(address.port)

    def rebooted(self):
        try:
            self.process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            raise Failure("the Mac process did not end on reboot within 10 s", {}) from None
        self.start()

    def pause(self):
        self.process.send_signal(subprocess.signal.SIGSTOP)
        self.paused = True

    def stop(self):
        if self.process is None:
            return
        if self.paused:
            self.process.send_signal(subprocess.signal.SIGCONT)
        self.mac.stop(self.process)


def run(arguments):
    data = load_data()
    media = dict(item.split("=", 1) for item in arguments.media)
    steps = [dict(step) for part in data["scenarios"][arguments.scenario] for step in data["parts"][part]]
    device = None
    arguments.output.mkdir(parents=True, exist_ok=True)
    if arguments.mac:
        environment = dict(item.split("=", 1) for item in arguments.mac_environment)
        device = MacDevice(arguments.mac, arguments.output / "storage", arguments.output / "device.log", environment)
        device.start()
        target = device.target
    else:
        target = arguments.target
    service = Service(target)
    suite = Run(service, data, media, arguments.output / "bundle", device, arguments.deadline_factor)
    started = time.monotonic()
    speed = None
    try:
        if arguments.speed:
            speed = dig(service.status(), "system.speed")
            steps[0]["do"] = [{"console": f"speed {arguments.speed}"}, {"reboot": True}] + steps[0]["do"]
            steps.insert(1, {"do": [], "wait": f"speed-{arguments.speed}", "took": 1})
        suite.scenario(steps)
        print(f"Scenario {arguments.scenario} passed in {time.monotonic() - started:.0f} s against {target}")
        (arguments.output / "timings.json").write_text(json.dumps(suite.timings) + "\n")
        result = 0
    except Failure as failure:
        where = suite.write_bundle(failure)
        (arguments.output / "reason.txt").write_text(f"{failure}\n{where}\n")
        result = 1
    except Unanswered as error:
        print(f"FAILED before the first step: {error}")
        result = 1
    finally:
        if speed and speed != arguments.speed:
            try:
                service.console(f"speed {speed}")
            except Unanswered as error:
                print(f"The speed {speed} was not restored: {error}")
        if arguments.proof:
            suite.sheet(arguments.proof)
        if device:
            device.stop()
    return result


def ppm(path):
    data = Path(path).read_bytes()
    fields = data.split(maxsplit=4)
    width, height = int(fields[1]), int(fields[2])
    return width, height, data[len(data) - width * height * 3:]


def frame_observation(conditions, path, names):
    width, height, pixels = ppm(path)
    text_path = Path(str(path) + ".txt")
    observed = {"text": text_path.read_text(errors="replace") if text_path.exists() else "", "spots": {}}
    rows = frame_rows(width, height, pixels)
    sizes = {}
    for name in names:
        size = tuple(conditions.all[name].get("picture", SMALLEST_PICTURE))
        if conditions.all[name].get("picture") and size not in sizes:
            sizes[size] = frame_size(rows, size)
        left, top = (width - size[0]) // 2, (height - size[1]) // 2
        means = []
        for x, y, w, h in conditions.rectangles(name):
            total = [0, 0, 0]
            for row in range(top + y, top + y + h):
                for column in range(left + x, left + x + w):
                    index = (row * width + column) * 3
                    for channel in range(3):
                        total[channel] += pixels[index + channel]
            means.append(tuple(round(value / (w * h)) for value in total))
        observed["spots"][name] = means
    return observed, sizes


def table(arguments, by_frame=None):
    data = load_data()
    conditions = Conditions(data)
    build = arguments.build
    frames = {}
    for name, condition in conditions.all.items():
        for frame in condition.get("frames", []):
            frames.setdefault(frame, []).append(name)
    for frame in data.get("other_frames", []):
        frames.setdefault(frame, [])
    findings = []
    missing = [frame for frame in frames if not (build / frame).exists()]
    rows = []
    for frame, owners in frames.items():
        if frame in missing:
            continue
        observed, sizes = frame_observation(conditions, build / frame, conditions.all)
        start = len(findings)
        matched = []
        for name in conditions.all:
            size = tuple(conditions.all[name].get("picture", ()))
            observed["size"] = size if sizes.get(size) else None
            results = [result for result in conditions.check(name, observed) if not result[0].startswith("status")]
            if passed(results):
                matched.append(name)
            elif name in owners:
                misses = "; ".join(f"{result[0]} wants {result[1]} got {result[2]}" for result in results if not result[3])
                findings.append(f"FAIL condition {name} does not match its frame {frame}: {misses}")
        for name in matched:
            if name not in owners:
                findings.append(f"FAIL condition {name} wrongly matches {frame} of {', '.join(owners) or 'no condition'}")
        if by_frame is not None:
            by_frame[frame] = findings[start:]
        rows.append(f"{frame:40} {', '.join(owners) or '-':30} matched: {', '.join(matched) or '-'}")
    return rows, findings, missing


def frame_rows(width, height, pixels):
    return [pixels[y * width * 3:(y + 1) * width * 3] for y in range(height)]


def frame_size(rows, size):
    width, height = len(rows[0]) // 3, len(rows)
    left, top = (width - size[0]) // 2, (height - size[1]) // 2
    outside_rows = rows[:top] + rows[top + size[1]:]
    if any(row.strip(b"\0") for row in outside_rows):
        return False
    return not any(row[:left * 3].strip(b"\0") or row[(left + size[0]) * 3:].strip(b"\0") for row in rows[top:top + size[1]])


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def pins(data):
    current = {}
    for folder, pin_file in data["pins"]:
        for line in (FIRMWARE / pin_file).read_text().splitlines():
            digest, name = line.split(maxsplit=1)
            current[f"{folder}/{name.lstrip('*')}"] = digest
    return current


def ties():
    recorded = {}
    for line in TIES.read_text().splitlines():
        digest, name = line.split(maxsplit=1)
        recorded[name] = digest
    return recorded


def check(arguments):
    data = load_data()
    current = pins(data)
    recorded = ties()
    users = {}
    for name, condition in data["conditions"].items():
        for frame in condition.get("frames", []):
            users.setdefault(frame, []).append(name)
    findings = []
    if recorded.get("device-conditions.json") != sha256(DATA):
        findings.append("FAIL device-conditions.json changed since its table was proven: run device-suite.py record")
    frames = set(users) | set(data.get("other_frames", []))
    by_frame = None
    for frame in sorted(frames):
        if frame not in recorded:
            findings.append(f"FAIL {frame} has no proven hash in device-probes.sha256: run device-suite.py record")
        elif frame in current and current[frame] != recorded[frame]:
            path = arguments.build / frame
            names = ", ".join(users.get(frame, ["(no condition, other frame)"]))
            if path.exists() and sha256(path) == current[frame]:
                if by_frame is None:
                    by_frame = {}
                    table(arguments, by_frame)
                hits = by_frame.get(frame, [])
                findings += hits or [f"FAIL pin of {frame} changed and {names} still hold on it: run device-suite.py record"]
            else:
                findings.append(f"FAIL pin of {frame} changed, the probe set of {names} is unproven on it: run its Gate, then device-suite.py record")
    for finding in findings:
        print(finding)
    verified = sum(frame in current and current[frame] == recorded.get(frame) for frame in frames)
    print(f"device probes: {verified} of {len(frames)} frames tied to their pins, {len(findings)} findings")
    return 1 if findings else 0


def record(arguments):
    rows, findings, missing = table(arguments)
    print("\n".join(rows))
    data = load_data()
    current = pins(data)
    stale = [frame for frame in current if frame in {line.split()[0] for line in rows} and sha256(arguments.build / frame) != current[frame]]
    for problem in [f"FAIL frame {frame} is missing: run its Gate" for frame in missing] + findings + [f"FAIL frame {frame} differs from its pin" for frame in stale]:
        print(problem)
    if missing or findings or stale:
        return 1
    frames = sorted({frame for condition in data["conditions"].values() for frame in condition.get("frames", [])} | set(data.get("other_frames", [])))
    TIES.write_text("".join(f"{sha256(arguments.build / frame)}  {frame}\n" for frame in frames) + f"{sha256(DATA)}  device-conditions.json\n")
    print(f"Table: {len(rows)} frames x {len(data['conditions'])} conditions, no wrong match. Recorded {TIES}")
    return 0


def show_table(arguments):
    rows, findings, missing = table(arguments)
    print("\n".join(rows))
    for problem in [f"FAIL frame {frame} is missing" for frame in missing] + findings:
        print(problem)
    print(f"Table: {len(rows)} frames x {len(load_data()['conditions'])} conditions, {len(findings)} wrong matches, {len(missing)} frames missing")
    return 1 if findings or missing else 0


def proof_tool():
    sys.dont_write_bytecode = True
    specification = importlib.util.spec_from_file_location("gate_proof", FIRMWARE / "tools" / "gate-proof.py")
    module = importlib.util.module_from_spec(specification)
    specification.loader.exec_module(module)
    return module


def sheet(arguments):
    data = load_data()
    conditions = Conditions(data)
    tool = proof_tool()
    tiles = []
    for name, condition in conditions.all.items():
        if not condition.get("frames") or not condition.get("spots"):
            continue
        width, height, pixels = ppm(arguments.build / condition["frames"][0])
        image = bytearray(pixels)
        left, top = (width - condition["picture"][0]) // 2, (height - condition["picture"][1]) // 2
        for x, y, w, h in conditions.rectangles(name):
            for offset in range(-2, max(w, h) + 2):
                for px, py in ((x + offset, y - 2), (x + offset, y + h + 1), (x - 2, y + offset), (x + w + 1, y + offset)):
                    if x - 2 <= px <= x + w + 1 and y - 2 <= py <= y + h + 1:
                        index = ((top + py) * width + left + px) * 3
                        if 0 <= index < len(image) - 2:
                            image[index:index + 3] = b"\xff\x00\x00"
        tiles.append([bytes(image[row * width * 3:(row + 1) * width * 3]) for row in range(height)])
    output = arguments.output
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(tool.sheet(tiles))
    print(f"Sheet: {output} ({len(tiles)} conditions, first frame each, spots in red)")
    return 0


def propose(arguments):
    data = load_data()
    conditions = Conditions(data)
    own = data["conditions"][arguments.condition]
    picture = own["picture"]

    def crop(frame):
        width, height, pixels = ppm(arguments.build / frame)
        left, top = (width - picture[0]) // 2, (height - picture[1]) // 2
        return lambda x, y: pixels[((top + y) * width + left + x) * 3:((top + y) * width + left + x) * 3 + 3]

    mine = [crop(frame) for frame in own["frames"]]
    others = sorted({frame for name, condition in data["conditions"].items() if condition.get("picture") == picture
                     for frame in condition.get("frames", []) if frame not in own["frames"]}
                    | {frame for frame in data.get("other_frames", []) if frame_size(frame_rows(*ppm(arguments.build / frame)), picture)})
    other_pixels = [crop(frame) for frame in others]
    avoid = [tuple(int(value) for value in box.split(",")) for box in arguments.avoid]
    margin = conditions.size // 2 + arguments.margin
    candidates = []
    for y in range(margin, picture[1] - margin, 2):
        for x in range(margin, picture[0] - margin, 2):
            if any(x0 <= x <= x1 and y0 <= y <= y1 for x0, y0, x1, y1 in avoid):
                continue
            first = mine[0](x, y)
            if all(pixel(x + dx, y + dy) == first for pixel in mine for dx in range(-margin, margin + 1) for dy in range(-margin, margin + 1)):
                excluded = {index for index, other in enumerate(other_pixels)
                            if max(abs(a - b) for a, b in zip(other(x, y), first)) > 3 * conditions.tolerance}
                candidates.append((x, y, first, excluded))
    chosen = []
    cover = [0] * len(others)
    while len(chosen) < arguments.count and candidates:
        def worth(candidate):
            gain = sum(1 for index in candidate[3] if cover[index] < 2)
            spread = min((abs(candidate[0] - spot[0]) + abs(candidate[1] - spot[1]) for spot in chosen), default=999)
            return gain, min(spread, 160)
        best = max(candidates, key=worth)
        candidates = [candidate for candidate in candidates if abs(candidate[0] - best[0]) + abs(candidate[1] - best[1]) >= 24]
        chosen.append(best)
        for index in best[3]:
            cover[index] += 1
    spots = [{"at": [x, y], "colour": hex_colour(rgb)} for x, y, rgb, _ in chosen]
    print(json.dumps(spots))
    if arguments.write:
        own["spots"] = spots + [spot for spot in own.get("spots", []) if spot.get("keep")]
        DATA.write_text(json.dumps(data, indent=1, ensure_ascii=False) + "\n")
    weak = [frame for frame, count in zip(others, cover) if count < 2]
    print(f"{len(chosen)} spots; other frames of this size told apart by two spots or more: {len(others) - len(weak)} of {len(others)}"
          + (f", weak: {', '.join(weak)}" if weak else ""))
    return 0


def stress(arguments):
    setting = load_data()["stress"]
    seconds, lines = setting["seconds"], setting["lines"]
    arguments.output.mkdir(parents=True, exist_ok=True)
    device = MacDevice(arguments.mac, arguments.output / "storage", arguments.output / "device.log", {})
    device.start()
    service = Service(device.target)
    started = time.monotonic()
    resets = 0
    try:
        with service.socket("console") as console:
            console.setblocking(False)
            payload = b"help"
            while time.monotonic() - started < seconds:
                service.request("guest/reset", "POST")
                resets += 1
                for _ in range(lines):
                    mask = os.urandom(4)
                    console.sendall(bytes([0x81, 0x80 | len(payload)]) + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(payload)))
                    try:
                        while console.recv(65536):
                            pass
                    except BlockingIOError:
                        pass
                service.status()
    except (Unanswered, OSError) as error:
        failure = f"FAIL the Mac process stopped answering after {resets} Guest resets in {time.monotonic() - started:.0f} s: {error}"
    else:
        failure = None
    try:
        device.stop()
    except AssertionError as error:
        failure = failure or str(error)
    if failure:
        print(failure)
        return 1
    print(f"ok   the Mac process answered through {resets} Guest resets with console output in {seconds} s")
    return 0


def captures(arguments):
    service = Service(arguments.target)
    arguments.output.mkdir(parents=True, exist_ok=True)
    damaged = 0
    for number in range(1, arguments.count + 1):
        picture = arguments.output / f"{number:02}.jpg"
        picture.write_bytes(service.request("screen.jpg"))
        data = picture.read_bytes()
        decoded = subprocess.run(["djpeg", "-strict", "-outfile", os.devnull, str(picture)], capture_output=True, text=True)
        holes = [match.start() for match in re.compile(rb"\0{32,}").finditer(data, data.index(b"\xff\xda"))]
        broken = decoded.returncode != 0 or bool(holes)
        damaged += broken
        print(f"{'FAIL' if broken else 'ok  '} {picture} {len(data)} bytes, zero runs at {holes} {decoded.stderr.strip()}")
    print(f"{damaged} of {arguments.count} captures damaged")
    return 1 if damaged else 0


def control(arguments):
    setting = load_data()["controls"][arguments.name]
    value = setting.get(arguments.field, [] if arguments.field == "environment" else "")
    print("\n".join(value) if isinstance(value, list) else value)
    return 0


def main():
    signal.signal(signal.SIGTERM, lambda number, frame: sys.exit(128 + number))
    parser = argparse.ArgumentParser(description="Remote verification through the Service interface")
    commands = parser.add_subparsers(dest="command", required=True)
    runner = commands.add_parser("run")
    runner.add_argument("--target")
    runner.add_argument("--mac", type=Path)
    runner.add_argument("--mac-environment", action="append", default=[])
    runner.add_argument("--scenario", default="definition-of-done")
    runner.add_argument("--speed")
    runner.add_argument("--media", action="append", default=[])
    runner.add_argument("--output", type=Path, required=True)
    runner.add_argument("--proof", type=Path)
    runner.add_argument("--deadline-factor", type=float)
    for name in ("table", "record", "check", "sheet", "propose"):
        command = commands.add_parser(name)
        command.add_argument("--build", type=Path, default=FIRMWARE / "build" / "native")
        if name == "sheet":
            command.add_argument("--output", type=Path, required=True)
        if name == "propose":
            command.add_argument("condition")
            command.add_argument("--count", type=int, default=6)
            command.add_argument("--margin", type=int, default=2)
            command.add_argument("--avoid", action="append", default=[])
            command.add_argument("--write", action="store_true")
    stresser = commands.add_parser("stress")
    stresser.add_argument("--mac", type=Path, required=True)
    stresser.add_argument("--output", type=Path, required=True)
    capturer = commands.add_parser("captures")
    capturer.add_argument("--target", required=True)
    capturer.add_argument("--output", type=Path, required=True)
    capturer.add_argument("--count", type=int, default=10)
    controls = commands.add_parser("control")
    controls.add_argument("name")
    controls.add_argument("field", choices=("environment", "expect"))
    arguments = parser.parse_args()
    handlers = {"run": run, "table": show_table, "record": record, "check": check, "sheet": sheet, "propose": propose, "control": control, "stress": stress, "captures": captures}
    return handlers[arguments.command](arguments)


if __name__ == "__main__":
    sys.exit(main())
