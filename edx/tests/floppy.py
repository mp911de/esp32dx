import runpy
import subprocess
from pathlib import Path


def floppy(edx, request, work, storage):
    def state():
        system = edx("status")["system"]
        assert "floppy" in system, system
        return system["floppy"]

    def mount(path, *flags, backing=None):
        applied = edx("floppy", "mount", path, *flags)["floppy"]
        assert applied == state(), applied
        assert not applied["pending"] and applied["outcome"] == "ok", applied
        assert applied["source"] == "/" + path.lstrip("/"), applied
        assert applied["backing"] == (backing or applied["source"]), applied
        assert applied["read_write"] is ("--read-write" in flags), applied
        assert applied["fork"] is ("--fork" in flags), applied

    def eject():
        applied = edx("floppy", "eject")["floppy"]
        assert applied == state() and applied["source"] == applied["backing"] == "", applied

    image = work / "Disk1.img"
    with image.open("xb") as file:
        file.truncate(1440 * 1024)
    subprocess.run(["/sbin/newfs_msdos", "-f", "1440", image], check=True, capture_output=True)
    edx("storage", "upload", image)
    entries = edx("storage", "list")["entries"]
    assert any(e["name"] == image.name and e["size"] == image.stat().st_size for e in entries), entries
    edx("storage", "upload", image, expected=3)
    edx("storage", "download", "/Disk1.img", "download.img")
    assert (work / "download.img").read_bytes() == image.read_bytes()

    original = image.read_bytes()
    image.write_bytes(original[:-512] + b"\1" * 512)
    listed = [e for e in edx("storage", "list")["entries"] if e["name"] != image.name]
    edx("storage", "upload", image, expected=3)
    assert (storage / image.name).read_bytes() == original
    edx("storage", "upload", "--force", image)
    assert (storage / image.name).read_bytes() == image.read_bytes()
    assert [e for e in edx("storage", "list")["entries"] if e["name"] != image.name] == listed

    revision = state()["revision"]
    mount("Disk1.img")
    (work / "other.bin").write_bytes(original)
    failure = edx("storage", "upload", "--force", "other.bin", "/Disk1.img", expected=3)
    assert failure["http_status"] == 409 and "In use by the Guest." in failure["message"], failure
    assert (storage / image.name).read_bytes() == image.read_bytes()
    current = state()
    assert current["revision"] != revision
    request("guest/media?drive=floppy&expected=" + revision, "PUT", expected=409)
    assert state() == current
    for suffix in ("&path=%00", "&path=/", "&path=/Disk1.img&fork=2", "&read_write=1"):
        request("guest/media?drive=floppy&expected=" + current["revision"] + suffix, "PUT", expected=400)
        assert state() == current
    mount("/Disk1.img")
    edx("floppy", "mount", "Disk1.img", "--read-write", expected=3)
    active = state()
    assert active["backing"] == "/Disk1.img" and not active["read_write"], active
    eject()
    mount("Disk1.img", "--read-write")
    (storage / "bad.img").write_bytes(b"bad")
    edx("floppy", "mount", "/bad.img", expected=3)
    active = state()
    assert active["backing"] == "/Disk1.img" and active["read_write"] and not active["pending"], active
    previous = storage / "bad-fork.img"
    previous.write_bytes(b"keep")
    edx("floppy", "mount", "/bad.img", "--fork", expected=3)
    assert previous.read_bytes() == b"keep"
    assert state()["backing"] == "/Disk1.img"
    eject()

    fork = storage / "Disk1-fork.img"
    mount("Disk1.img", "--fork", backing="/Disk1-fork.img")
    assert fork.read_bytes() == image.read_bytes()
    eject()
    fork.write_bytes(b"stale")
    mount("Disk1.img", "--fork", "--read-write", backing="/Disk1-fork.img")
    eject()
    assert fork.read_bytes() == image.read_bytes() == (storage / image.name).read_bytes()

    setup = storage / "discs/setup"
    setup.mkdir()
    local = work / "Save.dat"
    local.write_bytes(b"original")
    edx("storage", "upload", local, "/discs/setup/")
    mount("/discs/setup")
    fat = runpy.run_path(str(Path(__file__).resolve().parents[2] / "firmware/native/net-fat.py"))["Fat"]

    def snapshot():
        image, = (storage / "EDXWORK").glob("*.TMP")
        return fat(image.read_bytes()).read("SAVE.DAT")

    assert snapshot() == b"original"
    (setup / local.name).write_bytes(b"changed")
    assert snapshot() == b"original"
    mount("/discs/setup")
    assert snapshot() == b"changed"
    for name, size, message in (
        ("too long a name.txt", 1, "Expected unique DOS 8.3 files. Check too long a name.txt."),
        ("FULL.BIN", 1457664, "Folder exceeds 224 entries or 1.44 MB floppy capacity."),
    ):
        with (setup / name).open("xb") as file:
            file.truncate(size)
        edx("floppy", "mount", "/discs/setup", expected=3)
        failed = state()
        assert failed["outcome"] == "failed" and failed["error"] == message, failed
        assert snapshot() == b"changed"
        (setup / name).unlink()
    (setup / local.name).write_bytes(local.read_bytes())
    eject()
    assert not list((storage / "EDXWORK").glob("*.TMP"))
    edx("cdrom", "mount", "setup")
    edx("floppy", "mount", "/discs/setup", "--read-write", expected=3)
    assert state()["source"] == ""
    edx("cdrom", "eject")
    mount("/discs/setup", "--read-write")
    edx("cdrom", "mount", "setup", expected=3)
    edx("storage", "upload", local, "/discs/setup/OTHER.DAT", expected=3)
    edx("storage", "upload", "--force", local, "/discs/setup/", expected=3)
    eject()

    folder = storage / "discs/setup-fork"
    mount("/discs/setup", "--fork", backing="/discs/setup-fork")
    assert (folder / local.name).read_bytes() == local.read_bytes()
    eject()
    (folder / "STALE.TXT").touch()
    (folder / local.name).write_bytes(b"old")
    mount("/discs/setup", "--read-write", "--fork", backing="/discs/setup-fork")
    assert list(folder.iterdir()) == [folder / local.name]
    eject()
    assert (folder / local.name).read_bytes() == local.read_bytes() == (setup / local.name).read_bytes()
    print("ok   SD transfers, Drive A revisions, failed swaps, image and folder forks, Exchange conflicts")
