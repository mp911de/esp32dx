#!/usr/bin/env python3

import base64
import json
import os
import re
import select
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

CHROME = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
USAGE = """Usage: browser.py URL [--size WIDTHxHEIGHT] STEP...

Drives the page in headless Chrome and exits with 1 when a step fails.
  --wait SELECTOR            wait until an element matches
  --click SELECTOR           click the middle of the element
  --move DX,DY               move the mouse by DX,DY from where it is
  --button down|up           press or release the left mouse button
  --key CODE                 press and release a key, by KeyboardEvent.code
  --text TEXT                type TEXT into the focused field
  --expect SELECTOR=TEXT     wait until the element's text contains TEXT
  --inside SELECTOR=BOX      wait until every shown SELECTOR match lies between BOX's left and right edges
  --select SELECTOR=VALUE    choose the option with VALUE in a select element
  --file SELECTOR=FILE       choose FILE in a file field
  --screenshot FILE.png      save the page as it is shown
  --scheme dark|light        set the colour scheme the page prefers
  --pause MILLISECONDS       let the page work
  --until-file FILE          wait until FILE exists, at most 60 s"""
TIMEOUT = 10
SAMPLES = Path(__file__).resolve().parent.parent / "build" / "proof"


class WebSocket:
    def __init__(self, url):
        host, port, path = re.fullmatch(r"ws://([^:/]+):(\d+)(/.*)", url).groups()
        self.socket = socket.create_connection((host, int(port)), timeout=TIMEOUT)
        key = base64.b64encode(os.urandom(16)).decode()
        self.socket.sendall(
            f"GET {path} HTTP/1.1\r\nHost: {host}:{port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
            f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n".encode())
        reply = b""
        while b"\r\n\r\n" not in reply:
            reply += self.socket.recv(1)
        if b" 101 " not in reply.split(b"\r\n", 1)[0]:
            raise ConnectionError(reply.decode(errors="replace"))

    def read(self, count):
        data = b""
        while len(data) < count:
            part = self.socket.recv(count - len(data))
            if not part:
                raise ConnectionError("The socket closed")
            data += part
        return data

    def send(self, text):
        payload = text.encode()
        mask = os.urandom(4)
        length = len(payload)
        if length < 126:
            header = struct.pack(">BB", 0x81, 0x80 | length)
        elif length < 65536:
            header = struct.pack(">BBH", 0x81, 0x80 | 126, length)
        else:
            header = struct.pack(">BBQ", 0x81, 0x80 | 127, length)
        self.socket.sendall(header + mask + bytes(byte ^ mask[index % 4] for index, byte in enumerate(payload)))

    def receive(self):
        message = b""
        while True:
            first, second = self.read(2)
            length = second & 0x7F
            if length == 126:
                length = struct.unpack(">H", self.read(2))[0]
            elif length == 127:
                length = struct.unpack(">Q", self.read(8))[0]
            payload = self.read(length)
            if first & 0x0F == 8:
                raise ConnectionError("The socket closed")
            if first & 0x0F in (0, 1, 2):
                message += payload
                if first & 0x80:
                    return message.decode()


TRAIL = """
window.__trail = [];
const note = (...entry) => window.__trail.push([Math.round(performance.now()), ...entry]);
for (const kind of ["pointerdown", "click"]) {
  addEventListener(kind, (event) => note(kind, event.target.id || event.target.tagName), true);
}
for (const kind of ["toggle", "close"]) {
  document.addEventListener(kind, (event) => note(kind, event.target.id, event.target.open), true);
}
const original = window.fetch;
window.fetch = async (url, ...rest) => {
  note("fetch", String(url));
  try {
    const reply = await original(url, ...rest);
    note("fetched", String(url), reply.status);
    return reply;
  } catch (failure) {
    note("fetch failed", String(url));
    throw failure;
  }
};
"""
AT_POINT = """(() => {{ const e = document.elementFromPoint({x}, {y}); const r = document.querySelector({selector})?.getBoundingClientRect();
 return [Math.round(performance.now()), e ? e.id || e.tagName : null, r && [r.x, r.y, r.width, r.height],
 [...document.querySelectorAll("dialog[open]")].map((d) => d.id)]; }})()"""

OPEN_DIALOGS = """[Math.round(performance.now()), [...document.querySelectorAll("dialog[open]")].map((d) => d.id)]"""


class Page:
    def __init__(self, url, width, height):
        self.profile = tempfile.mkdtemp(prefix="esp386dx-browser.")
        self.chrome = subprocess.Popen(
            [CHROME, "--headless=new", "--remote-debugging-port=0", f"--user-data-dir={self.profile}",
             f"--window-size={width},{height}", "--no-first-run", "--no-default-browser-check", "about:blank"],
            stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        port = self.listening()
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/json/list", timeout=TIMEOUT) as reply:
            target = next(entry for entry in json.load(reply) if entry["type"] == "page")
        self.socket = WebSocket(target["webSocketDebuggerUrl"])
        self.serial = 0
        self.mouse = (0, 0)
        self.clicked = None
        self.call("Page.enable")
        self.call("Page.addScriptToEvaluateOnNewDocument", source=TRAIL)
        self.call("Page.navigate", url=url)

    def listening(self):
        said = b""
        deadline = time.monotonic() + TIMEOUT
        while True:
            ready = select.select([self.chrome.stderr], [], [], max(0, deadline - time.monotonic()))[0]
            chunk = os.read(self.chrome.stderr.fileno(), 4096) if ready else b""
            said += chunk
            found = re.search(rb"DevTools listening on ws://127\.0\.0\.1:(\d+)/", said)
            if found:
                return found.group(1).decode()
            if not chunk:
                break
        last = " | ".join(said.decode(errors="replace").splitlines()[-5:])
        if ready:
            raise RuntimeError(f"Chrome did not start, exit {self.chrome.wait()}: {last}")
        samples = ", ".join(map(str, self.stalled()))
        raise RuntimeError(f"Chrome did not report its DevTools port within {TIMEOUT} s and was stopped with its children. "
                           f"Samples of the stalled processes: {samples}. Chrome said: {last}")

    def stalled(self):
        children = subprocess.run(["pgrep", "-P", str(self.chrome.pid)], check=False, capture_output=True, text=True).stdout.split()
        pids = [self.chrome.pid, *map(int, children)]
        SAMPLES.mkdir(parents=True, exist_ok=True)
        samples = [SAMPLES / f"chrome-start-stall-{pid}.txt" for pid in pids]
        for pid, sample in zip(pids, samples):
            subprocess.run(["sample", str(pid), "1", "-file", str(sample)], check=False, capture_output=True, timeout=TIMEOUT)
        for pid in pids:
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
        self.chrome.wait()
        shutil.rmtree(self.profile, ignore_errors=True)
        return samples

    def close(self):
        self.chrome.terminate()
        self.chrome.wait(timeout=TIMEOUT)
        shutil.rmtree(self.profile, ignore_errors=True)

    def call(self, method, **parameters):
        self.serial += 1
        self.socket.send(json.dumps({"id": self.serial, "method": method, "params": parameters}))
        while True:
            reply = json.loads(self.socket.receive())
            if reply.get("id") == self.serial:
                if "error" in reply:
                    raise RuntimeError(f"{method}: {reply['error']['message']}")
                return reply["result"]

    def evaluate(self, expression):
        result = self.call("Runtime.evaluate", expression=expression, returnByValue=True, awaitPromise=True)
        if "exceptionDetails" in result:
            raise RuntimeError(result["exceptionDetails"]["exception"].get("description", "The page threw"))
        return result["result"].get("value")

    def evidence(self):
        if self.clicked is None:
            return
        target, (at, hit, rect, dialogs) = self.clicked
        print(f"Evidence: click on {target} at {at} ms hit {hit}, target rectangle {rect}, open dialogs {dialogs}")
        print(f"Evidence: now {self.evaluate(OPEN_DIALOGS)}")
        for entry in (self.evaluate("window.__trail") or [])[-40:]:
            print(f"Evidence: {entry}")

    def until(self, expression, what):
        deadline = time.monotonic() + TIMEOUT
        while time.monotonic() < deadline:
            value = self.evaluate(expression)
            if value:
                return value
            time.sleep(0.1)
        raise TimeoutError(what)

    def move(self, x, y, kind="mouseMoved", **more):
        self.mouse = (x, y)
        self.call("Input.dispatchMouseEvent", type=kind, x=x, y=y, **more)

    def step(self, name, value):
        target = value
        if name in ("--select", "--expect", "--inside", "--file"):
            target, value = value.split("=", 1)
        selector = json.dumps(target)
        if name == "--wait":
            self.until(f"!!document.querySelector({selector})", f"Nothing matches {value}")
        elif name == "--click":
            box = self.until(
                f"(() => {{ const e = document.querySelector({selector}); if (!e) return null;"
                " e.scrollIntoView({block: 'center'}); const r = e.getBoundingClientRect();"
                " return r.width ? [r.x + r.width / 2, r.y + r.height / 2] : null; })()", f"Nothing to click at {value}")
            self.move(box[0], box[1])
            self.clicked = (value, self.evaluate(AT_POINT.format(x=box[0], y=box[1], selector=selector)))
            self.move(box[0], box[1], "mousePressed", button="left", buttons=1, clickCount=1)
            self.move(box[0], box[1], "mouseReleased", button="left", buttons=0, clickCount=1)
        elif name == "--move":
            dx, dy = (int(part) for part in value.split(","))
            self.move(self.mouse[0] + dx, self.mouse[1] + dy)
        elif name == "--button":
            down = value == "down"
            self.move(self.mouse[0], self.mouse[1], "mousePressed" if down else "mouseReleased", button="left",
                      buttons=1 if down else 0, clickCount=1)
        elif name == "--key":
            text = {"Enter": "\r"}.get(value)
            more = {"text": text, "windowsVirtualKeyCode": 13} if text else {}
            self.call("Input.dispatchKeyEvent", type="keyDown" if text else "rawKeyDown", code=value, key=value, **more)
            self.call("Input.dispatchKeyEvent", type="keyUp", code=value, key=value)
        elif name == "--select":
            chosen = json.dumps(value)
            self.until(
                f"(() => {{ const e = document.querySelector({selector});"
                f" if (!e || ![...e.options].some((o) => o.value === {chosen})) return false;"
                f" e.value = {chosen}; e.dispatchEvent(new Event('change', {{bubbles: true}})); return true; }})()",
                f"{target} never offered {chosen}")
        elif name == "--text":
            self.call("Input.insertText", text=value)
        elif name == "--expect":
            expected = json.dumps(value)
            self.until(f"(document.querySelector({selector})?.textContent ?? '').includes({expected})",
                       f"{target} never showed {expected}")
        elif name == "--inside":
            box = json.dumps(value)
            self.until(
                f"(() => {{ const b = document.querySelector({box})?.getBoundingClientRect();"
                f" const all = [...document.querySelectorAll({selector})].filter((e) => e.getClientRects().length);"
                " if (!b || !all.length) return false;"
                " return all.every((e) => { const r = e.getBoundingClientRect();"
                " return r.left >= b.left && r.right <= b.right; }); })()",
                f"{target} is not inside {value}")
        elif name == "--file":
            field = self.call("Runtime.evaluate", expression=f"document.querySelector({selector})")["result"]["objectId"]
            self.call("DOM.setFileInputFiles", files=[str(Path(value).resolve())], objectId=field)
        elif name == "--screenshot":
            Path(value).write_bytes(base64.b64decode(self.call("Page.captureScreenshot", format="png")["data"]))
            print(f"Screenshot: {Path(value).resolve()}")
        elif name == "--scheme":
            self.call("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": value}])
        elif name == "--until-file":
            end = time.monotonic() + 60
            while not Path(value).exists():
                if time.monotonic() > end:
                    raise TimeoutError(f"{value} never appeared")
                time.sleep(0.05)
        elif name == "--pause":
            time.sleep(int(value) / 1000)
        else:
            sys.exit(USAGE)


def main():
    arguments = sys.argv[1:]
    if len(arguments) < 3 or len(arguments) % 2 == 0:
        sys.exit(USAGE)
    url, steps = arguments[0], arguments[1:]
    width, height = 1280, 800
    if steps[0] == "--size":
        width, height = (int(part) for part in steps[1].split("x"))
        steps = steps[2:]
    if not Path(CHROME).exists():
        sys.exit(f"browser.py needs {CHROME}")
    page = Page(url, width, height)
    try:
        for name, value in zip(steps[::2], steps[1::2]):
            try:
                page.step(name, value)
            except (TimeoutError, RuntimeError, ConnectionError) as failure:
                print(f"FAIL {name} {value}: {failure}")
                page.evidence()
                return 1
            print(f"ok   {name} {value}")
        return 0
    finally:
        page.close()


if __name__ == "__main__":
    sys.exit(main())
