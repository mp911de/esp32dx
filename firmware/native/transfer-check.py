import argparse
import http.client
import json
import os
import random
import shutil
import socket
import subprocess
import sys
import threading
import time
import urllib.parse
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mac_process

PART = 256 << 10
UPLOADS = Path("temp/http/uploads")
IDENTITY = "0123456789abcdef"
QUICK = 1
STALL = 10
BUSY = (429, "2")
LARGE = random.Random(6).randbytes(8 * PART)
NATIVE = Path(__file__).resolve().parent.parent / "build/native"


def require(valid, text):
    if not valid:
        raise AssertionError(text)


class Device:
    def __init__(self, name, guest=None, library=None):
        self.folder = OUTPUT / name
        self.storage = self.folder / "storage"
        self.guest = guest
        self.library = library
        shutil.rmtree(self.folder, ignore_errors=True)
        self.storage.mkdir(parents=True)

    def __enter__(self):
        environment = {"ESP386_STORAGE": str(self.storage)}
        if self.library:
            environment["DYLD_INSERT_LIBRARIES"] = str(NATIVE / self.library)
        if self.guest:
            (self.storage / self.guest).parent.mkdir(parents=True)
            shutil.copyfile(NATIVE / "freedos-cdrom.img", self.storage / self.guest)
            large = self.folder / "LARGE.BIN"
            large.write_bytes(LARGE)
            subprocess.run([NATIVE / "diskview-tool", self.storage / self.guest, "write", "LARGE.BIN", large], check=True, stdout=subprocess.DEVNULL)
            environment |= {"ESP386_BIOS": str(NATIVE / "bios.bin"), "ESP386_VGA_BIOS": str(NATIVE / "vgabios.bin"),
                            "ESP386_SETTINGS": str(self.folder / "settings")}
        self.mac = mac_process.Mac(BINARY, environment, self.folder / "device.log", boot_guest=False)
        address = urllib.parse.urlsplit(self.mac.base)
        self.address = (address.hostname, address.port)
        return self

    def __exit__(self, *_):
        self.mac.close()

    def kill(self):
        self.mac.process.kill()
        self.mac.process.wait()
        self.mac.log.close()

    def call(self, method, path, body=None, headers=None, timeout=60):
        connection = http.client.HTTPConnection(*self.address, timeout=timeout)
        try:
            connection.request(method, "/api/v1/" + path, body, headers or {})
            reply = connection.getresponse()
            return reply.status, reply.read(), reply.headers
        finally:
            connection.close()

    def raw(self, head, body=b"", window=None):
        client = socket.socket(socket.AF_INET6 if ":" in self.address[0] else socket.AF_INET)
        client.settimeout(30)
        if window:
            client.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, window)
        client.connect(self.address)
        client.sendall(head.encode() + body)
        return client

    def stalled_upload(self, name="stalled.bin", identity=None, sent=1000):
        query = f"path=/{name}" + (f"&id={identity}&offset=0&total={PART}&crc=0" if identity else "")
        return self.raw(f"PUT /api/v1/files/content?{query} HTTP/1.1\r\nHost: x\r\nContent-Length: {PART}\r\n\r\n", bytes(sent))

    def stalled_download(self, path):
        return self.raw(f"GET /api/v1/files/content?path={path} HTTP/1.1\r\nHost: x\r\n\r\n", window=4096)

    def seconds(self):
        began = time.monotonic()
        require(self.call("GET", "status")[0] == 200, "status failed")
        return time.monotonic() - began

    def part(self, path, identity, offset, data, total, crc=None, extra=""):
        crc = zlib.crc32(data) if crc is None else crc
        route = "image/content" if extra.startswith("&image=") else "files/content"
        status, body, headers = self.call(
            "PUT", f"{route}?path={path}&id={identity}&offset={offset}&total={total}&crc={crc:08x}{extra}", data)
        return status, json.loads(body) if body.startswith(b"{") else body.decode(), headers.get("Retry-After")

    def send(self, path, identity, data, extra=""):
        offset = self.part(path, identity, 0, b"", len(data), extra=extra)[1]["offset"]
        first = offset
        while True:
            status, reply, _ = self.part(path, identity, offset, data[offset:offset + PART], len(data), extra=extra)
            require(status == 200, f"part at {offset} answered {status} {reply}")
            offset = reply["offset"]
            if reply["complete"]:
                return first, reply

    def parts(self):
        folder = self.storage / UPLOADS
        return sorted(path.name for path in folder.iterdir()) if folder.is_dir() else []


def waited(test, what, seconds=STALL):
    return mac_process.until(test, what, seconds)


def closed_after(client, began, seconds=30):
    client.settimeout(seconds)
    reply = b""
    try:
        while chunk := client.recv(65536):
            reply += chunk
    except ConnectionError:
        pass
    return time.monotonic() - began, reply


def header(name):
    with Device(name) as device:
        client = device.raw("GET /api/v1/status HTTP/1.1\r\nX-Slow: ")
        stop = threading.Event()

        def drip():
            try:
                while not stop.wait(0.3):
                    client.sendall(b"x")
            except OSError:
                pass
        thread = threading.Thread(target=drip)
        thread.start()
        try:
            longest = device.seconds()
        finally:
            stop.set()
            thread.join()
            client.close()
        require(longest < 3, f"a header that drips in held another request for {longest:.1f} s")
        return f"a header that drips in holds another request for {longest:.1f} s"


def stall(name):
    with Device(name) as device:
        (device.storage / "big.bin").write_bytes(bytes(50 * PART))
        began = time.monotonic()
        upload, download = device.stalled_upload(), device.stalled_download("/big.bin")
        longest = max(device.seconds() for _ in range(20))
        require(longest < QUICK, f"a stalled upload and a stalled download held another request for {longest:.1f} s")
        ended, reply = closed_after(upload, began)
        require(b" 408 " in reply.split(b"\r\n")[0], f"the stalled upload got {reply[:60]}")
        require(ended < STALL, f"the stalled upload ended after {ended:.1f} s")
        waited(lambda: device.call("PUT", "files/content?path=/after.bin", b"after")[0] == 200, "both places stayed taken")
        download.close()
        waited(lambda: not device.parts(), "the stalled upload left its file")
        require(not (device.storage / "stalled.bin").exists(), "the stalled upload wrote its target")
        return f"beside a stalled upload and a stalled download a request takes {longest:.2f} s, the upload gets 408 after {ended:.1f} s"


def busy(name):
    with Device(name) as device:
        first, second = device.stalled_upload("a.bin"), device.stalled_upload("b.bin")
        waited(lambda: len(device.parts()) == 2, "two uploads did not start")
        for size in (3, 2 * PART):
            status, _, headers = device.call("PUT", "files/content?path=/c.bin", bytes(size))
            require((status, headers.get("Retry-After")) == BUSY, f"a third upload of {size} bytes answered {status}")
        status, _, headers = device.call("GET", "files/content?path=/none")
        require((status, headers.get("Retry-After")) == BUSY, f"a third download answered {status}")
        require(device.seconds() < QUICK, "two stalled uploads held another request")
        second.close()
        waited(lambda: len(device.parts()) == 1, "a broken upload stayed")
        status, _, headers = device.call("PUT", "files/content?path=/a.bin", b"a")
        require((status, headers.get("Retry-After")) == BUSY, f"a second upload of the same file answered {status}")
        first.close()
        data = random.Random(1).randbytes(8 * PART + 3)
        waited(lambda: device.call("PUT", "files/content?path=/c.bin", b"c")[0] == 200, "the places did not come free")
        results = []
        threads = [threading.Thread(target=lambda n=n: results.append(device.send(f"/{n}.bin", n * 16, data))) for n in "de"]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        require(len(results) == 2 and all((device.storage / f"{n}.bin").read_bytes() == data for n in "de"),
                "two uploads at once are not identical")
        return "a third transfer gets 429 with Retry-After, two at once arrive identical"


def plain(name):
    with Device(name) as device:
        data = random.Random(2).randbytes(5 * PART + 7)
        for body in (b"old", data, b""):
            status, reply, _ = device.call("PUT", "files/content?path=/plain.bin", body)
            require(status == 200 and json.loads(reply)["size"] == len(body), f"a plain upload answered {status} {reply}")
            require((device.storage / "plain.bin").read_bytes() == body, "a plain upload differs")
        (device.storage / "read.bin").write_bytes(data)
        status, body, headers = device.call("GET", "files/content?path=/read.bin")
        require((status, body, headers["Content-Length"]) == (200, data, str(len(data))), f"a download answered {status}")
        tag = headers["ETag"]
        status, body, _ = device.call("GET", "files/content?path=/read.bin", headers={"Range": f"bytes={PART + 5}-", "If-Range": tag})
        require((status, body) == (206, data[PART + 5:]), f"a continued download answered {status}")
        status, body, _ = device.call("GET", "files/content?path=/read.bin", headers={"Range": "bytes=5-", "If-Range": '"old"'})
        require((status, body) == (200, data), f"a continued download of a changed file answered {status}")
        expected = [("PUT", "files/content?path=/missing/x", 404), ("PUT", "files/create?path=/read.bin", 409),
                    ("GET", "files/content?path=/missing", 404), ("PUT", "files/content?path=/temp/http/x", 400),
                    ("GET", "files?path=/temp/http", 400), ("PUT", "files/content?path=/temp", 409),
                    ("GET", "files/content", 400)]
        for method, path, wanted in expected:
            status = device.call(method, path, b"x" if method == "PUT" else None)[0]
            require(status == wanted, f"{method} {path} answered {status}, not {wanted}")
        status = device.part("/x", IDENTITY, 0, bytes(PART), 1 << 32)[0]
        require(status == 413, f"a file of 4 GB answered {status}")
        client = device.raw("PUT /api/v1/files/content?path=/x HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\n", b"5\r\nhello\r\n0\r\n\r\n")
        reply = closed_after(client, time.monotonic())[1]
        require(b" 411 " in reply.split(b"\r\n")[0] and not (device.storage / "x").exists(), f"a chunked upload got {reply[:60]}")
        require(not device.parts(), f"refused uploads left {device.parts()}")
        return "plain uploads, downloads, continued downloads and refusals answer as before, temp/http is private"


def missing(name):
    with Device(name, library="libcard-realpath.dylib") as device:
        require(device.call("PUT", "files/content?path=/file", b"x")[0] == 200, "an upload beside the missing folder failed")
        part = f"&id={IDENTITY}&offset=0&total={PART}&crc=0"
        for target in ("content?path=/missing/x", "create?path=/missing/x", f"content?path=/missing/x{part}",
                       "content?path=/missing/deeper/x"):
            began = time.monotonic()
            client = device.raw(f"PUT /api/v1/files/{target} HTTP/1.1\r\nHost: x\r\nContent-Length: {PART}\r\n\r\n", bytes(1000))
            answer = client.recv(65536).split(b"\r\n")[0]
            seconds = time.monotonic() - began
            client.close()
            require(b" 404 " in answer and seconds < QUICK, f"PUT files/{target} got {answer} after {seconds:.1f} s")
            require(not device.parts(), f"PUT files/{target} stored {device.parts()}")
        status, reply, _ = device.call("PUT", "files/content?path=/missing/x", bytes(PART))
        require(status == 404, f"a whole upload into a missing folder answered {status} {reply}")
        return "an upload into a missing folder gets 404 before its body is stored, with the realpath of ESP-IDF"


def resume(name):
    data = random.Random(3).randbytes(6 * PART + 77)
    device = Device(name)
    with device:
        require(json.loads(device.call("GET", "status")[1]).get("upload_part") == PART, "status names no upload_part")
        offset = 0
        for _ in range(3):
            offset = device.part("/disk.img", IDENTITY, offset, data[offset:offset + PART], len(data))[1]["offset"]
        broken = device.raw(f"PUT /api/v1/files/content?path=/disk.img&id={IDENTITY}&offset={offset}&total={len(data)}&crc=0 HTTP/1.1\r\n"
                            f"Host: x\r\nContent-Length: {PART}\r\n\r\n", data[offset:offset + PART // 2])
        part = device.storage / UPLOADS / f"{IDENTITY}.part"
        waited(lambda: part.stat().st_size > offset, "the fourth part did not start")
        device.kill()
        broken.close()
        require(not (device.storage / "disk.img").exists(), "a killed upload wrote its target")
        Device.__enter__(device)
        status, reply, _ = device.part("/disk.img", IDENTITY, offset, data[offset:offset + PART], len(data), 1)
        require(status == 422 and part.stat().st_size == offset, f"a damaged part answered {status} {reply}")
        status, reply, _ = device.part("/disk.img", IDENTITY, 0, data[:PART], len(data))
        require((status, reply["offset"]) == (409, offset), f"a wrong offset answered {status} {reply}")
        first, _ = device.send("/disk.img", IDENTITY, data)
        require(first == offset, f"the upload went on at {first}, not {offset}")
        require((device.storage / "disk.img").read_bytes() == data, "the continued upload differs")
        require(not device.parts(), f"the upload left {device.parts()}")
    return f"a killed upload goes on at {offset} bytes and arrives identical, a damaged part gets 422"


def locked(name):
    with Device(name, guest="images/drive.img") as device:
        base = device.mac.base
        mac_process.boot(base)
        whole = "files/content?path=/images/drive.img"
        part = "image/content?image=/images/drive.img&path=/LARGE.BIN"
        clients = [device.raw(f"GET /api/v1/{path} HTTP/1.1\r\nHost: x\r\n\r\n", window=4096) for path in (whole, part)]
        for client in clients:
            client.recv(1)
        began = time.monotonic()
        device.call("POST", "images/active?name=drive.img")
        device.call("POST", "guest/reset")
        took = time.monotonic() - began
        require(took < QUICK, f"two downloads held the Guest restart for {took:.1f} s")
        mac_process.until(lambda: mac_process.system(base)["state"] == "preboot", "the Guest did not restart", STALL)
        mac_process.boot(base)
        for client in clients:
            length = len(closed_after(client, time.monotonic())[1])
            require(length < len(LARGE), f"a download went on after the Guest start, {length} bytes")
        require(device.call("GET", part)[:2] == (200, LARGE), "a file inside the Guest's image cannot be read")
        for method, path, wanted in (("GET", whole, 423), ("PUT", whole, 409), ("PUT", part + "&replace=1", 409),
                                     ("DELETE", "files?path=/images/drive.img", 409)):
            status = device.call(method, path, b"x" if method == "PUT" else None)[0]
            require(status == wanted, f"{method} {path} answered {status}, not {wanted}")
        require(mac_process.system(base)["state"] == "running", "the Guest does not run")
        return "a Guest start takes its image from two downloads, then the whole image gets 423, a file inside 200, a write 409"


def cleanup(name):
    device = Device(name)
    folder = device.storage / UPLOADS
    (folder / "folder").mkdir(parents=True)
    now = time.time()
    ages = {folder / "old.part": 660, folder / "fresh.part": 540, folder / "folder/old": 660, folder.parent / "old": 660,
            device.storage / "old": 660, folder / "unset.part": now - 315532800}
    for path, age in ages.items():
        path.write_bytes(b"x")
        os.utime(path, (now - age, now - age))
    with device:
        waited(lambda: not (folder / "old.part").exists(), "an upload file of 11 minutes stayed")
        waited(lambda: (folder / "unset.part").stat().st_mtime > now - 60, "a file without a date did not get today's")
        kept = [path for path in ages if path.name != "old.part" and not path.exists()]
        require(not kept, f"the cleanup removed {kept}")
    return "an unfinished upload goes after 10 minutes, younger files, folders and files elsewhere stay"


def inside(name):
    with Device(name) as device:
        image = device.storage / "drive.img"
        shutil.copyfile(NATIVE / "freedos-cdrom.img", image)
        data = random.Random(4).randbytes(3 * PART + 9)
        target = "&image=/drive.img"
        _, reply = device.send("/LONGFILE.BIN", IDENTITY, data, target)
        require(reply["name"] == "LONGFILE.BIN", f"the upload into the image answered {reply}")
        status, body, _ = device.call("GET", "image/content?image=/drive.img&path=/LONGFILE.BIN")
        require((status, body) == (200, data), f"reading it back answered {status}")
        status, body, _ = device.call("GET", "image/content?image=/drive.img&path=/LONGFILE.BIN", headers={"Range": f"bytes={2 * PART + 1}-"})
        require((status, body) == (206, data[2 * PART + 1:]), f"a range inside the image answered {status}")
        status, reply, _ = device.part("/LONGFILE.BIN", "f" * 16, 0, b"", len(data), extra=target)
        require(status == 409, f"a file that exists in the image answered {status} before its upload")
        status, body, _ = device.call("PUT", "image/content?image=/drive.img&path=/LONGFILE.BIN&replace=1", b"new")
        require(status == 200 and json.loads(body)["name"] == "LONGFILE.BIN", f"replacing it answered {status} {body}")
        clean = subprocess.run([NATIVE / "diskview-tool", image, "read", "LONGFILE.BIN"], capture_output=True, check=True).stdout
        require(clean == b"new", "the image does not hold the new file")
        return "files go into and out of a Disk image in parts, identical, a name that exists gets 409 before the upload"


def full(name):
    volume = OUTPUT / name / "card.dmg"
    device = Device(name)
    subprocess.run(["hdiutil", "create", "-quiet", "-size", "40m", "-fs", "MS-DOS FAT32", "-volname", "CARD", str(volume)], check=True)
    subprocess.run(["hdiutil", "attach", "-quiet", "-nobrowse", "-mountpoint", str(device.storage), str(volume)], check=True)
    try:
        with device:
            status = device.part("/big.bin", IDENTITY, 0, bytes(PART), 240 * PART)[0]
            require(status == 507 and not device.parts(), f"a file larger than the free space answered {status}")
            data = random.Random(5).randbytes(5 * PART)
            for body in (b"old", data):
                status = device.call("PUT", "files/content?path=/plain.bin", body)[0]
                require(status == 200 and (device.storage / "plain.bin").read_bytes() == body, f"an upload to the FAT volume answered {status}")
            return "a file larger than the free space gets 507 before its first byte is stored"
    finally:
        subprocess.run(["hdiutil", "detach", "-quiet", "-force", str(device.storage)], check=True)


CASES = [header, stall, busy, plain, missing, resume, locked, cleanup, inside, full]


def main():
    processes = [(case.__name__, subprocess.Popen([sys.executable, __file__, str(BINARY), str(OUTPUT), case.__name__],
                                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)) for case in CASES]
    failed = False
    for name, process in processes:
        text = process.communicate()[0].strip()
        failed |= process.returncode != 0
        print(text if process.returncode == 0 else f"FAIL {name}: {text.splitlines()[-1] if text else process.returncode}")
    return failed


parser = argparse.ArgumentParser()
parser.add_argument("binary", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("case", nargs="?", choices=[case.__name__ for case in CASES])
arguments = parser.parse_args()
BINARY, OUTPUT = arguments.binary.resolve(), arguments.output.resolve()
OUTPUT.mkdir(parents=True, exist_ok=True)
if arguments.case:
    print("ok   " + globals()[arguments.case](arguments.case))
else:
    sys.exit(main())
