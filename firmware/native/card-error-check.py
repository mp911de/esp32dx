import importlib.util
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import mac_process

SPEC = importlib.util.spec_from_file_location("console_check", Path(__file__).resolve().parent / "console-check.py")
CONSOLE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(CONSOLE)


class Device(mac_process.Mac):
    def __init__(self, binary, native, output, name):
        self.output = output
        self.native = native
        self.order = output / "card-fault"
        self.order.unlink(missing_ok=True)
        storage = output / "card-storage"
        shutil.rmtree(storage, ignore_errors=True)
        (storage / "images").mkdir(parents=True)
        self.image = storage / "images" / "guest.img"
        shutil.copyfile(native / "freedos-cdrom.img", self.image)
        (storage / "images" / ".active").write_text("guest.img\n")
        environment = {key: value for key, value in os.environ.items() if not key.startswith("ESP386_")}
        environment.update(ESP386_STORAGE=str(storage), ESP386_SETTINGS=str(output / "card-settings"), ESP386_EMBEDDED_BIOS="1",
                           DYLD_INSERT_LIBRARIES=str(native / "libcard-fault.dylib"), CARD_FAULT_FILE="guest.img",
                           CARD_FAULT_ORDER=str(self.order))
        super().__init__(binary, environment, output / f"card-{name}.log", boot_guest=False)

    def fail(self, kind, times):
        draft = self.order.with_suffix(".draft")
        draft.write_text(f"{kind} {times}\n")
        draft.rename(self.order)

    def errors(self):
        storage = CONSOLE.status(self.base)["storage"]
        return storage["retries"], storage["saved_reads"], storage["failures"]

    def frame(self, name):
        picture = self.output / f"{name}.jpg"
        frame = picture.with_suffix(".ppm")
        picture.write_bytes(CONSOLE.request(self.base, "screen.jpg"))
        subprocess.run(["djpeg", "-pnm", "-outfile", str(frame), str(picture)], check=True)
        return subprocess.run([str(self.native / "read-text"), str(frame)], check=True, capture_output=True, text=True).stdout

    def prompt(self):
        CONSOLE.wait_text(self.base, "Turkish")
        CONSOLE.request(self.base, "input/keys?codes=28,-28", "POST")
        CONSOLE.wait_text(self.base, "No  - Return to DOS")
        CONSOLE.request(self.base, "input/keys?codes=108,-108,28,-28", "POST")
        CONSOLE.wait_text(self.base, r"^C:\\>")


def stopped(device, name, sentence):
    mac_process.until(lambda: mac_process.system(device.base)["state"] == "stopped", f"the Guest did not stop after a failed {name}", 20)
    text = device.frame(f"card-{name}")
    assert sentence in text, f"the screen does not say {sentence!r}: {text}"
    assert "reset button" in text, f"the screen does not say how to go on: {text}"
    clock = mac_process.system(device.base)["clock"]
    CONSOLE.request(device.base, "guest/reset", "POST")
    mac_process.until(lambda: "The Guest stays stopped after a disk failure." in device.path.read_text(), "the reset was not refused", 5)
    system = mac_process.system(device.base)
    assert system["state"] == "stopped" and system["clock"] == clock, f"the Guest ran on: {system}"
    assert sentence in device.frame(f"card-{name}"), "the screen did not stay"
    print(f"ok   three failed {name}s in a row show '{sentence}', the Guest runs no further and a reset does not start it")


def main():
    if len(sys.argv) != 4:
        sys.exit("Usage: card-error-check.py MAC_BINARY NATIVE_BUILD OUTPUT")
    binary, native, output = (Path(argument).resolve() for argument in sys.argv[1:])
    with Device(binary, native, output, "read") as device:
        assert device.errors() == (0, 0, 0), f"the counters do not start at zero: {device.errors()}"
        device.fail("read", 1)
        mac_process.boot(device.base)
        device.prompt()
        assert device.errors() == (1, 1, 0), f"one failed read counted {device.errors()}"
        print("ok   FreeDOS boots through one failed disk read: retries 1, saved reads 1, failures 0")
        device.fail("read", 3)
        CONSOLE.request(device.base, "input/keys?codes=" + ",".join(f"{key},-{key}" for key in (32, 23, 19, 57, 53, 31, 28)), "POST")
        stopped(device, "read", "Disk read failed")
        assert device.errors() == (3, 1, 1), f"three failed reads counted {device.errors()}"
        print(f"ok   the status answers with {json.dumps(CONSOLE.status(device.base)['storage'])}")
    with Device(binary, native, output, "write") as device:
        mac_process.boot(device.base)
        device.prompt()
        device.fail("write", 3)
        CONSOLE.request(device.base, "input/keys?codes=" + ",".join(f"{key},-{key}" for key in (50, 32, 57, 45, 28)), "POST")
        stopped(device, "write", "Disk write failed")
        assert device.errors() == (2, 0, 1), f"three failed writes counted {device.errors()}"
        print("ok   three failed writes count as two retries, one failure and no saved read")


if __name__ == "__main__":
    main()
