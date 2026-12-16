import json
import re
import subprocess
import time
import urllib.request
from pathlib import Path

STOP_SECONDS = 10


def stop(process):
    if process.poll() is not None:
        return
    process.terminate()
    try:
        status = process.wait(timeout=STOP_SECONDS)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(timeout=5)
        raise AssertionError(f"FAIL the Mac process did not end within {STOP_SECONDS} s after TERM") from None
    if status != 0:
        raise AssertionError(f"FAIL the Mac process ended with status {status} after TERM, not cleanly")


def start(binary, environment, log_path, seconds=15):
    environment = {"ESP386_PORT": "0", **environment}
    path = Path(log_path)
    log = path.open("a")
    offset = log.tell()
    process = subprocess.Popen([str(binary)], env=environment, stdout=log, stderr=subprocess.STDOUT)
    deadline = time.monotonic() + seconds
    while True:
        announced = re.search(r"^Virtual console: (\S+)$", path.read_text()[offset:], re.MULTILINE)
        if announced:
            return process, log, announced.group(1)
        if process.poll() is not None or time.monotonic() > deadline:
            try:
                stop(process)
            finally:
                log.close()
            raise AssertionError(f"FAIL the Mac process did not announce the Virtual console: {path.read_text()[offset:]}")
        time.sleep(0.05)


def system(base):
    with urllib.request.urlopen(base + "api/v1/status", timeout=2) as reply:
        return json.load(reply)["system"]


def keys(base, codes):
    urllib.request.urlopen(urllib.request.Request(base + "api/v1/input/keys?codes=" + codes, method="POST"), timeout=2).close()


def until(test, what, seconds):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        value = test()
        if value:
            return value
        time.sleep(0.05)
    raise AssertionError(f"FAIL {what} within {seconds} s")


def boot(base, seconds=10):
    if system(base)["name"] != "guest":
        return
    until(lambda: system(base)["state"] == "preboot", "the Pre-boot screen did not appear", seconds)
    keys(base, "15,-15")
    until(lambda: not system(base)["counting"], "Tab did not stop the countdown", seconds)
    keys(base, "28,-28")
    until(lambda: system(base)["state"] == "running", "Enter did not start the Guest", seconds)


class Mac:
    def __init__(self, binary, environment, log_path, boot_guest=True):
        self.path = Path(log_path)
        self.path.write_text("")
        self.timed = "CONFIG_ESP386_SPEED_SELECTION=y" in (Path(binary).parent / "sdkconfig").read_text().splitlines()
        self.process, self.log, self.base = start(binary, environment, log_path)
        try:
            if boot_guest:
                boot(self.base)
        except BaseException:
            self.close()
            raise

    def clock(self, name):
        return name if self.timed else "default"

    def close(self):
        try:
            stop(self.process)
        finally:
            self.log.close()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()
