import concurrent.futures
import filecmp
import http.client
import json
import os
import runpy
import subprocess
import sys
import tempfile
import urllib.error
import urllib.parse
import urllib.request
import zipfile
from functools import partial
from pathlib import Path

EDX = Path(__file__).resolve().parents[1]
FIRMWARE = EDX.parent / "firmware"
BUILD = FIRMWARE / "build"
sys.path.insert(0, str(FIRMWARE / "native"))
sys.path.insert(0, str(EDX / "tests"))
import mac_process
from floppy import floppy


def request(base, path, method="POST", body=None, expected=200):
    req = urllib.request.Request(base + "api/v1/" + path, method=method, data=body)
    try:
        with urllib.request.urlopen(req, timeout=5) as response:
            result = json.load(response)
    except urllib.error.HTTPError as error:
        if error.code == expected:
            return
        raise AssertionError((path, error.code, error.read())) from error
    assert expected == 200, (path, result)
    return result


def sessions(base):
    def session(action, owner="", expected=200):
        path = f"input/session?action={action}"
        return request(base, path + (f"&owner={owner}" if owner else ""), expected=expected)

    owner = session("acquire")["owner"]
    session("acquire", expected=409)
    request(base, f"input/keys?codes=30&owner={owner}")
    request(base, f"input/mouse?buttons=1&owner={owner}")
    request(base, "input/keys?codes=-30", expected=409)
    request(base, "input/mouse?buttons=0", expected=409)
    assert mac_process.system(base)["buttons"] == 1
    session("renew", owner)
    session("release", owner)
    assert mac_process.system(base)["buttons"] == 0
    successor = session("acquire")["owner"]
    assert owner != successor
    request(base, f"input/mouse?buttons=2&owner={successor}")
    session("release", owner, expected=409)
    assert mac_process.system(base)["buttons"] == 2
    mac_process.until(lambda: mac_process.system(base)["buttons"] == 0, "expired input release", 15)
    session("release", successor, expected=409)
    request(base, "input/keys?codes=30,-30")
    print("ok   exclusive input, stale release and expiry")


def broken_put(base, path):
    target = urllib.parse.urlsplit(base)
    conn = http.client.HTTPConnection(target.hostname, target.port, timeout=5)
    try:
        conn.request("PUT", "/api/v1/" + path, b"short" * 2000, {"Content-Length": "20000"})
    finally:
        conn.close()


def uploads(base, storage):
    path = "files/create?path=/images/same.img"

    def publish(payload):
        req = urllib.request.Request(base + "api/v1/" + path, method="PUT", data=payload)
        try:
            with urllib.request.urlopen(req, timeout=10) as response:
                assert json.load(response)["size"] == len(payload)
                return payload
        except urllib.error.HTTPError as error:
            assert error.code == 409, error
            return None

    with concurrent.futures.ThreadPoolExecutor(2) as pool:
        results = list(pool.map(publish, [b"first", b"second"]))
    winner, = [value for value in results if value]
    assert (storage / "images/same.img").read_bytes() == winner
    request(base, "files/content?path=/images/same.img", "PUT", b"replacement")
    assert (storage / "images/same.img").read_bytes() == b"replacement"
    broken_put(base, "files/create?path=/images/partial.img")
    request(base, "files/create?path=/images/partial.img", "PUT", b"complete")
    broken_put(base, "files/content?path=/images/same.img")
    request(base, "files/content?path=/images/partial.img", "PUT", b"complete")
    assert (storage / "images/same.img").read_bytes() == b"replacement"
    assert not list((storage / "images").glob("ESP386*"))
    assert (storage / "images/partial.img").read_bytes() == b"complete"
    print("ok   competing uploads, replacement and interrupted write")


def private_paths(base, storage):
    folder = storage / "bundle"
    folder.mkdir()
    (folder / "visible.txt").write_bytes(b"visible")
    (folder / ".hidden").write_bytes(b"private")
    (folder / "ESP386.BAK").write_bytes(b"backup")
    (folder / "outside").symlink_to(storage.parent)
    (storage / "images/link.img").symlink_to(folder / ".hidden")
    for path in ("/images/.active", "/discs/%2einserted", "/bundle/./visible.txt",
                 "/bundle/../bundle/visible.txt", "/EdxWork./data", "/EDXWORK", "/esp386.tmp%20",
                 "/bundle/ESP386.BAK", "/bundle/outside/file", "/images/link.img"):
        request(base, "files/content?path=" + path, "GET", expected=400)
    request(base, "images/active?name=link.img", expected=400)
    request(base, "files/create?path=/bundle/outside/file", "PUT", b"private", expected=400)
    assert not (storage.parent / "file").exists()
    entries = request(base, "files?path=/bundle", "GET")["entries"]
    assert [entry["name"] for entry in entries] == ["visible.txt"], entries
    with zipfile.ZipFile(storage / "EDXWORK.zip", "w") as archive:
        archive.writestr("payload", "private")
    request(base, "files/unzip?path=/EDXWORK.zip", expected=400)
    request(base, "files/zip?path=/", expected=400)
    request(base, "files/zip?path=bundle")
    mac_process.until(lambda: request(base, "files/job", "GET")["state"] == "done", "safe ZIP", 5)
    with zipfile.ZipFile(storage / "bundle.zip") as archive:
        assert archive.namelist() == ["bundle/", "bundle/visible.txt"], archive.namelist()
    with zipfile.ZipFile(storage / "unsafe.zip", "w") as archive:
        archive.writestr("nested/ESP386.TMP", "private")
    request(base, "files/unzip?path=/unsafe.zip")
    mac_process.until(lambda: request(base, "files/job", "GET")["state"] == "failed", "unsafe ZIP", 5)
    assert not (storage / "unsafe/nested/ESP386.TMP").exists()
    print("ok   private paths, links and archive boundaries")


def release_burst(base):
    for total in (137, 273):
        owner = request(base, "input/session?action=acquire")["owner"]
        for start in range(120, 256, 50):
            codes = ",".join(map(str, range(start, min(start + 50, 256))))
            request(base, f"input/keys?owner={owner}&codes={codes}")
        mac_process.until(lambda n=total: mac_process.system(base)["screen_keys"] == n, "all keys delivered", 3)
        request(base, f"input/session?action=release&owner={owner}")


def screenshot(work):
    ppm = work / "screen.ppm"
    subprocess.run(["djpeg", "-outfile", ppm, work / "screen.jpg"], check=True)
    proof_tools = runpy.run_path(str(FIRMWARE / "tools/gate-proof.py"))
    rows = proof_tools["frame"](ppm)
    proof = BUILD / "proof/check-edx.png"
    proof.parent.mkdir(exist_ok=True)
    proof.write_bytes(proof_tools["sheet"]([rows]))
    print(f"Proof: {proof}")
    assert len(rows) == 400 and len(rows[0]) == 720 * 3
    title = [row[x:x + 3] for row in rows[16:32] for x in range(16 * 3, 90 * 3, 3)]
    assert sum(min(rgb) > 160 for rgb in title) > 70
    clock = [row[240 * 3:241 * 3] for row in rows[90:260]]
    assert any(red < 100 and min(green, blue) > 100 for red, green, blue in clock)


def replacements(base, edx, work, storage):
    def entries(*args):
        return {entry["name"]: entry for entry in edx(*args)["entries"]}

    copy = work / "copy.img"
    copy.write_bytes(b"replaced" * 1000)
    edx("hdd", "upload", copy, expected=3)
    assert (storage / "images/copy.img").read_bytes() != copy.read_bytes()
    other = (storage / "images/other.img").read_bytes()
    edx("hdd", "upload", "--force", copy)
    assert (storage / "images/copy.img").read_bytes() == copy.read_bytes()
    assert (storage / "images/other.img").read_bytes() == other

    file = work / "Replace.bin"
    old, new = b"old" * 9000, os.urandom(50001)
    file.write_bytes(old)
    edx("hdd", "file", "upload", "dos.img", file, "/DATA.BIN")
    before = entries("hdd", "file", "list", "dos.img")
    file.write_bytes(new)
    failure = edx("hdd", "file", "upload", "dos.img", file, "/DATA.BIN", expected=3)
    assert failure["http_status"] == 409 and "exists already" in failure["message"], failure
    image = "image/content?image=/images/dos.img&path=/DATA.BIN"
    broken_put(base, image + "&replace=1")
    edx("hdd", "file", "download", "dos.img", "/DATA.BIN", "Kept.bin")
    assert (work / "Kept.bin").read_bytes() == old
    assert entries("hdd", "file", "list", "dos.img") == before
    result = edx("hdd", "file", "upload", "--force", "dos.img", file, "/data.bin")
    assert result["name"] == "DATA.BIN", result
    edx("hdd", "file", "download", "dos.img", "/DATA.BIN", "Replaced.bin")
    assert (work / "Replaced.bin").read_bytes() == new
    after = entries("hdd", "file", "list", "dos.img")
    assert after.pop("DATA.BIN")["size"] == len(new) and before.pop("DATA.BIN")["size"] == len(old)
    assert after == before, after
    request(base, "image/folder?image=/images/dos.img&path=/FOLDER")
    failure = edx("hdd", "file", "upload", "--force", "dos.img", file, "/FOLDER", expected=3)
    assert "is a folder" in failure["message"], failure
    print("ok   upload --force replaces files, an interrupted one keeps the old file")


def commands(base, work, storage):
    target = urllib.parse.urlsplit(base).netloc

    def edx(*args, expected=0):
        result = subprocess.run([EDX / "edx", "--target", target, "--json", *args],
                                cwd=work, capture_output=True, timeout=60, check=False)
        assert result.returncode == expected, (args, result.returncode, result.stdout, result.stderr)
        return json.loads(result.stdout)["error" if expected else "result"]

    def assert_listed(name, *args):
        entries = edx(*args)["entries"]
        assert any(entry["name"] == name for entry in entries), (name, entries)

    script = work / "pause.json"
    script.write_text(json.dumps({
        "conditions": {"paused": {"status": {"system.state": "preboot", "system.counting": False}}},
        "steps": [{"do": [{"keys": "15,-15"}], "wait": "paused", "timeout": 5}],
    }))
    mac_process.until(lambda: mac_process.system(base)["state"] == "preboot", "Pre-boot", 5)
    edx("kvm", "script", script)
    assert mac_process.system(base)["screen_keys"] == 1
    edx("kvm", "screenshot", "-o", "screen.jpg")
    screenshot(work)
    release_burst(base)
    edx("hdd", "create", "128", "--fat", "--name", "dos.img")
    edx("hdd", "create", "1", "--name", "other.img")
    edx("hdd", "create", "1", "--name", "other.img", expected=3)
    edx("hdd", "download", "other.img", "copy.img")
    edx("hdd", "upload", "copy.img")
    assert filecmp.cmp(storage / "images/copy.img", work / "copy.img", shallow=False)
    file = work / "Payload.txt"
    file.write_bytes(b"edx test\r\n")
    edx("hdd", "file", "upload", "dos.img", file, "/TEST.TXT")
    assert_listed("TEST.TXT", "hdd", "file", "list", "dos.img")
    edx("hdd", "file", "download", "dos.img", "/TEST.TXT", "FromImage.txt")
    assert (work / "FromImage.txt").read_bytes() == file.read_bytes()
    replacements(base, edx, work, storage)
    edx("hdd", "select", "dos.img")
    request(base, "guest/reset")
    mac_process.until(lambda: mac_process.system(base)["counting"], "Guest reset", 5)
    mac_process.boot(base)
    edx("hdd", "select", "other.img")
    assert edx("hdd", "list")["selected"] == "other.img"
    assert edx("status")["system"]["attached"] == "dos.img"
    assert_listed("TEST.TXT", "ls", "C:/")
    edx("cp", "c:/TEST.TXT", "FromGuest.txt")
    assert (work / "FromGuest.txt").read_bytes() == file.read_bytes()
    edx("hdd", "file", "upload", "dos.img", file, "/BUSY.TXT", expected=3)
    edx("hdd", "file", "upload", "--force", "dos.img", file, "/TEST.TXT", expected=3)
    attached = (storage / "images/dos.img").read_bytes()
    failure = edx("hdd", "upload", "--force", "copy.img", "dos.img", expected=3)
    assert failure["http_status"] == 409 and "In use by the Guest." in failure["message"], failure
    assert (storage / "images/dos.img").read_bytes() == attached
    edx("cp", file, "d:/")
    assert_listed(file.name, "ls", "D:/")
    edx("cp", "D:/Payload.txt", "FromDisc.txt")
    assert (work / "FromDisc.txt").read_bytes() == file.read_bytes()
    edx("cp", file, "D:/again.txt")
    request(base, "guest/media?drive=cdrom&expected=/discs/other", "PUT", expected=409)
    request(base, "guest/media?drive=cdrom&expected=empty&path=/discs/exchange", "PUT", expected=409)
    assert mac_process.system(base)["cdrom"] == "/discs/exchange"
    assert (storage / "discs/exchange/again.txt").read_bytes() == file.read_bytes()
    changed = work / "Changed.txt"
    changed.write_bytes(b"a replacement on the disc\r\n")
    edx("cp", changed, "D:/again.txt", expected=3)
    assert (storage / "discs/exchange/again.txt").read_bytes() == file.read_bytes()
    edx("cp", "--force", changed, "D:/again.txt")
    assert (storage / "discs/exchange/again.txt").read_bytes() == changed.read_bytes()
    assert (storage / "discs/exchange" / file.name).read_bytes() == file.read_bytes()
    failure = edx("cdrom", "upload", "--force", file, "exchange/again.txt", expected=3)
    assert failure["http_status"] == 409 and "In use by the Guest." in failure["message"], failure
    assert (storage / "discs/exchange/again.txt").read_bytes() == changed.read_bytes()
    tree = work / "tree/sub"
    tree.mkdir(parents=True)
    for payload in (b"first", b"second, longer"):
        (tree / "deep.txt").write_bytes(payload)
        edx("cp", "-r", "-f", tree.parent, "D:/")
        assert (storage / "discs/exchange/tree/sub/deep.txt").read_bytes() == payload
    edx("cp", "-r", tree.parent, "D:/", expected=3)
    edx("cdrom", "eject")
    edx("cdrom", "delete", "exchange/again.txt", "--yes")
    assert not (storage / "discs/exchange/again.txt").exists()
    edx("cdrom", "upload", file, "exchange/upload.txt")
    edx("cdrom", "upload", changed, "exchange/upload.txt", expected=3)
    edx("cdrom", "upload", "-f", changed, "exchange/upload.txt")
    assert (storage / "discs/exchange/upload.txt").read_bytes() == changed.read_bytes()
    edx("cdrom", "upload", "-f", file, "exchange/upload.txt")
    assert_listed("upload.txt", "cdrom", "list", "exchange")
    edx("cdrom", "download", "exchange/upload.txt", "FromFolder.txt")
    assert (work / "FromFolder.txt").read_bytes() == file.read_bytes()
    edx("cdrom", "mount", "exchange")
    assert mac_process.system(base)["cdrom"] == "/discs/exchange"
    print("ok   KVM, FAT16, attached versus selected, live reads and disc remount")
    floppy(edx, partial(request, base), work, storage)


def main():
    binary = BUILD / "mac/esp386dx.elf"
    environment = {k: v for k, v in os.environ.items() if not k.startswith("ESP386_")}
    with tempfile.TemporaryDirectory(dir=BUILD, prefix="edx-") as directory:
        work = Path(directory)
        environment["ESP386_STORAGE"] = str(work / "dummy")
        with mac_process.Mac(binary, environment, work / "dummy.log", False) as dummy:
            sessions(dummy.base)
            uploads(dummy.base, work / "dummy")
            private_paths(dummy.base, work / "dummy")
        environment.update(ESP386_STORAGE=str(work / "guest"), ESP386_EMBEDDED_BIOS="1")
        with mac_process.Mac(binary, environment, work / "guest.log", False) as guest:
            commands(guest.base, work, work / "guest")


if __name__ == "__main__":
    main()
