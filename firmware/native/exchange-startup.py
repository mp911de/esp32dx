import json
import os
import shutil
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path
from urllib.parse import urlencode

import mac_process


def request(base, route, method="GET", data=None):
    message = urllib.request.Request(base + "api/v1/" + route, data=data, method=method)
    with urllib.request.urlopen(message, timeout=15) as reply:
        return reply.read()


def refused(base, route, method, data=None):
    try:
        request(base, route, method, data)
    except urllib.error.HTTPError as error:
        answer = (error.code, error.read().decode())
        assert answer == (409, "In use by the Guest."), f"{method} {route} answered {answer}"
        return
    raise AssertionError(f"Storage mutation was accepted: {method} {route}")


def cdrom(base):
    system = json.loads(request(base, "status"))["system"]
    assert system["name"] == "guest", system
    return system["cdrom"]


def insert(base, path=None):
    query = {"drive": "cdrom"}
    if path is not None:
        query["path"] = path
    request(base, "guest/media?" + urlencode(query), "POST")
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        if cdrom(base) == (path or ""):
            return
        time.sleep(0.01)
    raise AssertionError("Guest status does not name inserted disc")


class Device(mac_process.Mac):
    def __init__(self, binary, output, storage, generation, configured=None):
        environment = {key: value for key, value in os.environ.items() if not key.startswith("ESP386_")}
        environment.update(ESP386_STORAGE=str(storage), ESP386_SETTINGS=str(output / "settings"), ESP386_EMBEDDED_BIOS="1")
        if configured is not None:
            environment["ESP386_CDROM"] = str(storage / configured.lstrip("/"))
        super().__init__(binary, environment, output / f"process-{generation}.log")


def main():
    if len(sys.argv) != 3:
        sys.exit("Usage: exchange-startup.py MAC_BINARY OUTPUT")
    binary, directory = sys.argv[1:]
    output = Path(directory).resolve()
    output.mkdir(parents=True, exist_ok=True)
    storage = output / "storage"
    shutil.rmtree(storage, ignore_errors=True)
    folder = storage / "discs" / "folder"
    nested = folder / "nested"
    nested.mkdir(parents=True)
    original = b"Original Exchange disc data\r\n"
    (nested / "note.txt").write_bytes(original)
    (output / "settings").unlink(missing_ok=True)
    record = storage / "discs" / ".inserted"
    source = Path(binary).resolve().parent.parent / "native" / "exchange" / "one.iso"
    iso = storage / "discs" / "one.iso"
    shutil.copyfile(source, iso)
    payload = b"Upload after eject\r\n"
    content = "files/content?path=/discs/folder/nested/note.txt"
    with Device(binary, output, storage, 1) as device:
        assert cdrom(device.base) == "", "Fresh Guest unexpectedly contains a disc"
        insert(device.base, "/discs/folder")
        assert record.read_text().strip() == "/discs/folder", "Folder selection was not recorded"
        assert {path.relative_to(storage).as_posix() for path in storage.rglob("*") if path.is_file()} == {
            "discs/folder/nested/note.txt", "discs/one.iso", "discs/.inserted"
        }, "Folder insertion created a file on storage"
        refused(device.base, content, "PUT", payload)
        refused(device.base, "files/content?path=/discs/folder/new.txt", "PUT", payload)
        refused(device.base, "files?path=/discs/folder/nested/note.txt", "DELETE")
        assert request(device.base, content) == original, "Held folder stopped being readable"
        request(device.base, "guest/reset", "POST")
        assert cdrom(device.base) == "/discs/folder", "Reset ejected the folder disc"
        refused(device.base, content, "PUT", payload)
        assert (nested / "note.txt").read_bytes() == original
    with Device(binary, output, storage, 2) as device:
        assert cdrom(device.base) == "/discs/folder", "Restart lost the recorded folder disc"
        refused(device.base, content, "PUT", payload)
        insert(device.base)
        assert not record.exists() or record.read_text().strip() == "", "Eject left a recorded disc"
        request(device.base, content, "PUT", payload)
        assert request(device.base, content) == payload, "Upload did not succeed after eject"
        insert(device.base, "/discs/one.iso")
        refused(device.base, "files/content?path=/discs/one.iso", "PUT", payload)
        refused(device.base, "files?path=/discs/one.iso", "DELETE")
        assert iso.read_bytes() == source.read_bytes(), "Inserted ISO was changed"
        insert(device.base)
        request(device.base, "files/content?path=/discs/one.iso", "PUT", source.read_bytes())
        insert(device.base, "/discs/folder")
    with Device(binary, output, storage, 3, configured="/discs/one.iso") as device:
        assert cdrom(device.base) == "/discs/one.iso", "Configured CD-ROM did not override the record"
        insert(device.base)
    record.write_text("/discs/missing\n")
    with Device(binary, output, storage, 4) as device:
        assert cdrom(device.base) == "", "Missing recorded disc prevented an empty Guest start"
        message = "Recorded CD-ROM disc /discs/missing is unavailable. The drive is empty."
        assert device.path.read_text().count(message) == 1, "Missing disc did not produce one Debug console line"
    print("ok   Mac Guest folder insert, status, read-only hold, reset, restart, eject and upload")
    print("ok   ISO overwrite and delete refused, configured disc overrides record, missing record starts empty")


if __name__ == "__main__":
    main()
