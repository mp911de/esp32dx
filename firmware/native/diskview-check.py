#!/usr/bin/env python3

import hashlib
import os
import random
import re
import runpy
import shutil
import signal
import struct
import subprocess
import sys
import zlib
from pathlib import Path

FIXED_TIME = 946728000
BLOCK = 32768
READS_PER_BLOCK = 4
Fat = runpy.run_path(str(Path(__file__).with_name("net-fat.py")))["Fat"]
SANITIZER = ("AddressSanitizer", "runtime error", "LeakSanitizer")
failures = 0


def report(ok, text):
    global failures
    print(f"{'ok  ' if ok else 'FAIL'} diskview {text}")
    failures += 0 if ok else 1
    return ok


class Tool:
    def __init__(self, path):
        self.path = path

    def run(self, image, *arguments, read_only=False, timeout=60):
        command = [str(self.path)] + (["--read-only"] if read_only else []) + [str(image)] + [str(a) for a in arguments]
        try:
            result = subprocess.run(command, capture_output=True, timeout=timeout)
        except subprocess.TimeoutExpired:
            return None
        return result

    def tree(self, image):
        result = self.run(image, "tree")
        if result is None or result.returncode != 0:
            raise RuntimeError(f"tree of {image} failed: {result and result.stderr.decode()}")
        entries = {}
        for line in result.stdout.decode().splitlines():
            path, size, attributes, stamp = line.split("\t")
            entries[path.rstrip("/")] = (path.endswith("/"), int(size), attributes, stamp)
        return entries

    def read(self, image, path, offset=None):
        return self.run(image, "read", path, *([] if offset is None else [offset]))


class Volume:
    def __init__(self, image):
        with Path(image).open("rb") as stream:
            b = stream.read(512)
            boot = b[0] == 0xEB and b[2] == 0x90 or b[0] == 0xE9
            self.base = 0 if boot else struct.unpack_from("<I", b, 454)[0] * 512
            if self.base:
                stream.seek(self.base)
                b = stream.read(512)
        sector, self.per_cluster, reserved, self.fats, root_entries, total16 = struct.unpack_from("<HBHBHH", b, 11)
        self.fat_size = struct.unpack_from("<H", b, 22)[0] * sector
        total = total16 or struct.unpack_from("<I", b, 32)[0]
        self.cluster = self.per_cluster * sector
        self.size = total * sector
        self.fat = self.base + reserved * sector
        self.root = self.fat + self.fats * self.fat_size
        self.data = self.root + root_entries * 32
        self.clusters = (total * sector - (self.data - self.base)) // self.cluster
        self.bits = 12 if self.clusters < 4085 else 16

    def copies(self, image):
        with Path(image).open("rb") as stream:
            stream.seek(self.fat)
            return [stream.read(self.fat_size) for _ in range(self.fats)]

    def get(self, data, cluster):
        if self.bits == 16:
            return struct.unpack_from("<H", data, self.fat + cluster * 2)[0]
        value = struct.unpack_from("<H", data, self.fat + cluster * 3 // 2)[0]
        return value >> 4 if cluster & 1 else value & 0xFFF

    def put(self, data, cluster, value):
        for copy in range(self.fats):
            at = self.fat + copy * self.fat_size
            if self.bits == 16:
                struct.pack_into("<H", data, at + cluster * 2, value)
            else:
                offset = at + cluster * 3 // 2
                old = struct.unpack_from("<H", data, offset)[0]
                new = (old & 0xF) | (value << 4) if cluster & 1 else (old & 0xF000) | value
                struct.pack_into("<H", data, offset, new)

    def root_entry(self, data, name):
        for offset in range(self.root, self.data, 32):
            if data[offset:offset + 11] == name:
                return offset
        raise KeyError(name)


def fsck(image):
    volume = Volume(image)
    partition = Path(image).with_name(f"{Path(image).name}.fat")
    partition.write_bytes(Path(image).read_bytes()[volume.base:volume.base + volume.size])
    try:
        result = subprocess.run(["fsck_msdos", "-n", str(partition)], capture_output=True, text=True)
    finally:
        partition.unlink()
    output = (result.stdout + result.stderr).strip().splitlines()
    clean = result.returncode == 0 and all(line.startswith(("**", "Warning: ")) for line in output)
    return clean, output[-1] if output else ""


def walk_digest(entries, files):
    folders = total = digest = 0
    for path, (folder, size, attributes, stamp) in entries.items():
        bits = sum(bit for bit, letter in zip((1, 2, 4, 0x20), attributes) if letter != "-") | (0x10 if folder else 0)
        year, month, day, hour, minute, second = map(int, re.split("[- :]", stamp))
        record = path.replace("/", "\\").encode("cp850") + b"\0" + struct.pack(
            "<BHHI", bits, hour << 11 | minute << 5 | second // 2, (year - 1980) << 9 | month << 5 | day, size)
        folders += folder
        total += size
        digest = (digest + zlib.crc32(record + (b"" if folder else files[path]))) & 0xFFFFFFFF
    return [str(folders), str(len(files)), str(total), f"{digest:08X}"]


def guest_walk(build, image, work):
    walker, target, screen = work / "walker.img", work / "target.img", work / "walk.ppm.txt"
    shutil.copyfile(build / "freedos.img", walker)
    shutil.copyfile(image, target)
    result = Tool(build / "diskview-tool").run(walker, "write", "WALK.COM", build / "diskview" / "WALK.COM")
    if result is None or result.returncode != 0:
        sys.exit(f"FAIL diskview-tool could not write WALK.COM to {walker}")
    floppy = Volume(target).base == 0
    command = [build / "esp386dx-native", "--bios", build / "bios.bin", "--vga-bios", build / "vgabios.bin",
               "--boot", "floppy", "--floppy", walker, *([] if floppy else ["--disk", target]),
               "--key-after", "Do you want to proceed [Y,N]?", "--scan-codes", "49,28",
               "--after", "A:\\>", "--type", f"walk {'a' if floppy else 'c'}:\r", "--after-line", "WALK_READY",
               *(["--change-floppy", target, "--after-line", "WALK_READY"] if floppy else []), "--type", "\r",
               "--expect-line", "WALK_DONE", "--timeout", "120", "--screenshot", work / "walk.ppm"]
    screen.unlink(missing_ok=True)
    with open(work / "walk.log", "wb") as log:
        subprocess.run([str(part) for part in command], stdout=log, stderr=subprocess.STDOUT, timeout=180)
    lines = screen.read_text(errors="replace").splitlines() if screen.exists() else []
    return next((line.split()[1:] for line in lines if line.startswith("WALK ")), None)


def compare_readers(tool, build, image, work, label, written=None):
    entries = tool.tree(image)
    files = {}
    for path, (folder, *_) in sorted(entries.items()):
        if not folder:
            result = tool.read(image, path)
            files[path] = result.stdout if result is not None and result.returncode == 0 else None
    unread = [path for path, data in files.items() if data is None]
    report(not unread, f"{label}: our reader reads all {len(files)} files {unread[:4]}")
    if unread:
        return
    if written:
        wrong = [path for path, data in written.items() if files.get(path) != data]
        report(not wrong, f"{label}: our reader reads all {len(written)} written files byte for byte {wrong[:4]}")
    ours = walk_digest(entries, files)
    guest = guest_walk(build, image, work)
    report(guest == ours, f"{label}: FreeDOS in the Guest walks {' '.join(guest or ['nothing'])} as folders, files, "
           "bytes and digest of names, attributes, times, sizes and contents"
           + ("" if guest == ours else f", our reader {' '.join(ours)}"))
    largest = max(files, key=lambda path: entries[path][1])
    content = files[largest]
    cluster = Volume(image).cluster
    offsets = [1, cluster - 1, cluster, cluster + 1, len(content) - 1, len(content)]
    good = [o for o in offsets if (r := tool.read(image, largest, o)) is not None and r.stdout == content[o:]]
    report(good == offsets, f"{label}: {largest} read from offsets {offsets} equals the tail of the whole file")
    beyond = tool.read(image, largest, len(content) + 1)
    report(beyond.returncode == 1 and b"fewer than the offset" in beyond.stderr,
           f"{label}: an offset beyond the end is refused: {beyond.stderr.decode().strip()}")


def sources(folder):
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    generator = random.Random(386)
    content = {
        "BIG.BIN": bytes(generator.getrandbits(8) for _ in range(300001)),
        "EMPTY.TXT": b"",
        "Read me.txt": b"Mapped by the Exchange disc rule\r\n",
        "Grüße.txt": "Grüße aus der Datei\r\n".encode("cp850"),
    }
    for number in range(70):
        content[f"N{number:02d}.TXT"] = f"Entry {number:02d}\r\n".encode()
    for name, data in content.items():
        (folder / name).write_bytes(data)
        os.utime(folder / name, (FIXED_TIME, FIXED_TIME))
    return content


def free_bytes(image):
    summary = fsck(image)[1]
    found = re.search(r"\((\d+) clusters\)", summary)
    if found is None:
        sys.exit(f"FAIL fsck_msdos did not report the free clusters of {image}: {summary}")
    return int(found.group(1)) * Volume(image).cluster


def expect_stored(tool, image, arguments, stored, label):
    result = tool.run(image, *arguments)
    ok = result is not None and result.returncode == 0 and result.stdout.decode().strip() == stored
    report(ok, f"{label}: {' '.join(str(a) for a in arguments[:2])} stores {stored}"
           + ("" if ok else f" got {result and (result.stdout + result.stderr).decode().strip()}"))


def expect_refusal(tool, image, arguments, phrase, label, read_only=False):
    before = hashlib.sha256(Path(image).read_bytes()).hexdigest()
    result = tool.run(image, *arguments, read_only=read_only)
    error = result.stderr.decode().strip() if result else "timeout"
    same = hashlib.sha256(Path(image).read_bytes()).hexdigest() == before
    report(result is not None and result.returncode == 1 and phrase in error and same,
           f"{label}: refuses {arguments[0]} {arguments[1]} and leaves the image unchanged: {error}")


def check_writes(tool, build, base_image, work, label):
    image = work / f"{label}-written.img"
    shutil.copyfile(base_image, image)
    source = sources(work / "source")
    volume = Volume(image)
    free_before = free_bytes(image)
    s = work / "source"
    expect_refusal(tool, image, ["write", "OPEN.TXT", s / "EMPTY.TXT"], "open for reading only", label, read_only=True)
    expect_stored(tool, image, ["mkdir", "Neuer Ordner"], "NEUER_~1", label)
    expect_stored(tool, image, ["write", "NEUER_~1/BIG.BIN", s / "BIG.BIN"], "BIG.BIN", label)
    expect_stored(tool, image, ["write", "neuer_~1/empty.txt", s / "EMPTY.TXT"], "EMPTY.TXT", label)
    expect_stored(tool, image, ["write", "Read me.txt", s / "Read me.txt"], "READ_M~1.TXT", label)
    expect_stored(tool, image, ["write", "Read me.txt", s / "Read me.txt"], "READ_M~2.TXT", label)
    expect_stored(tool, image, ["write", "Grüße.txt", s / "Grüße.txt"], "GRÜßE.TXT", label)
    expect_stored(tool, image, ["mkdir", "MANY"], "MANY", label)
    for number in range(70):
        result = tool.run(image, "write", f"MANY/N{number:02d}.TXT", s / f"N{number:02d}.TXT")
        if result is None or result.returncode != 0:
            report(False, f"{label}: write MANY/N{number:02d}.TXT {result and result.stderr.decode()}")
    expect_stored(tool, image, ["rename", "MANY/N00.TXT", "Umbenannt.txt"], "UMBENA~1.TXT", label)
    result = tool.run(image, "delete", "MANY/N01.TXT")
    report(result.returncode == 0, f"{label}: deletes MANY/N01.TXT {result.stderr.decode().strip()}")
    expect_refusal(tool, image, ["write", "grüße.txt", s / "EMPTY.TXT"], "exists already", label)
    expect_refusal(tool, image, ["delete", "NEUER_~1"], "is not empty", label)
    expect_refusal(tool, image, ["write", "MISSING/A.TXT", s / "EMPTY.TXT"], "does not exist", label)
    clean, summary = fsck(image)
    report(clean, f"{label}: fsck_msdos -n finds nothing to repair after the writes: {summary}")
    copies = volume.copies(image)
    report(all(copy == copies[0] for copy in copies), f"{label}: all {len(copies)} FAT copies are equal")
    per_cluster = volume.cluster
    files = {"NEUER_~1/BIG.BIN": "BIG.BIN", "NEUER_~1/EMPTY.TXT": "EMPTY.TXT", "READ_M~1.TXT": "Read me.txt",
             "READ_M~2.TXT": "Read me.txt", "GRÜßE.TXT": "Grüße.txt", "MANY/UMBENA~1.TXT": "N00.TXT"}
    files.update({f"MANY/N{n:02d}.TXT": f"N{n:02d}.TXT" for n in range(2, 70)})
    expected = sum(-(-len(source[name]) // per_cluster) for name in files.values())
    expected += 1 + -(-(2 + 70) * 32 // per_cluster)
    free_after = free_bytes(image)
    report(free_before - free_after == expected * per_cluster,
           f"{label}: free space dropped by {free_before - free_after} bytes, {expected} clusters of {per_cluster}")
    compare_readers(tool, build, image, work, f"{label} after writes", {path: source[name] for path, name in files.items()})
    blocks = tool.run(image, "blocks", "NEUER_~1/BIG.BIN", BLOCK)
    reads = int(blocks.stderr.split()[0])
    least = -(-len(source["BIG.BIN"]) // BLOCK)
    report(blocks.stdout == source["BIG.BIN"] and reads <= READS_PER_BLOCK * least,
           f"{label}: BIG.BIN in steps of {BLOCK} bytes is identical and takes {reads} image reads for {least} steps")
    full = work / "full.bin"
    full.write_bytes(b"\xA5" * (free_after + per_cluster))
    expect_refusal_full(tool, image, full, label, free_after)
    return image


def expect_refusal_full(tool, image, full, label, free_before):
    result = tool.run(image, "write", "FULL.BIN", full)
    error = result.stderr.decode().strip()
    report(result.returncode == 1 and "The disk is full. Nothing was written." in error,
           f"{label}: a file larger than the free space is refused: {error}")
    clean, summary = fsck(image)
    report(clean and free_bytes(image) == free_before,
           f"{label}: after the refused write the free space is unchanged and fsck_msdos is clean: {summary}")


def clusters_in_order(image):
    fat = Fat(Path(image).read_bytes())
    owned, contents = [], {}

    def walk(folder, prefix):
        for name, attributes, first, size in fat.directory(folder):
            if name in (".", ".."):
                continue
            offsets = list(fat.chain(first))
            owned.extend((offset - fat.start) // fat.cluster_size + 2 for offset in offsets)
            if attributes & 16:
                walk(first, prefix + name + "/")
            else:
                contents[prefix + name] = b"".join(fat.data[o:o + fat.cluster_size] for o in offsets)[:size]

    walk(0, "")
    bad = 0xFF7 if fat.bits == 12 else 0xFFF7
    used = {cluster for cluster in range(2, fat.clusters + 2) if fat.next(cluster) not in (0, bad)}
    copies = Volume(image).copies(image)
    problems = [text for text, found in (("doubly used clusters", len(owned) != len(set(owned))),
                                         ("lost clusters", used - set(owned)),
                                         ("free clusters in a chain", set(owned) - used),
                                         ("different FAT copies", any(copy != copies[0] for copy in copies))) if found]
    return problems, contents, fat.clusters - len(used)


def check_replace(tool, base_image, work, label):
    image, source = work / "replace.img", work / "source.bin"
    shutil.copyfile(base_image, image)
    cluster = Volume(image).cluster
    generator = random.Random(1986)

    def data(size):
        source.write_bytes(generator.randbytes(size))
        os.utime(source, (FIXED_TIME, FIXED_TIME))
        return source

    def patch(path, offset, value):
        raw = bytearray(image.read_bytes())
        name, _, extension = path.partition(".")
        at = Volume(image).root_entry(raw, f"{name:<8}{extension:<3}".encode())
        raw[at + offset:at + offset + len(value)] = value
        image.write_bytes(raw)
        return struct.unpack_from("<H", raw, at + 26)[0]

    def replaced(path, size, case, stored=None, attributes="---A", count=1):
        before, entries = clusters_in_order(image), tool.tree(image)
        new = data(size).read_bytes()
        result = tool.run(image, "replace", path, source)
        name = stored or path.upper()
        report(result is not None and result.returncode == 0
               and result.stdout.decode().strip() == name.rsplit("/", 1)[-1],
               f"{label}: {case} is stored as {name} {result and result.stderr.decode().strip()}")
        after, now = clusters_in_order(image), tool.tree(image)
        old = len(before[1].get(name, b""))
        report(after[1].get(name) == new and now.get(name) == (False, size, attributes, "2000-01-01 12:00:00"),
               f"{label}: {case} has the new bytes, size and time, and attributes {attributes}: {now.get(name)}")
        for state, listed in ((before, entries), (after, now)):
            state[1].pop(name, None)
            listed.pop(name, None)
        clean, summary = fsck(image)
        report(before[1] == after[1] and entries == now and not after[0] and clean,
               f"{label}: {case} leaves every other file as it was and the FAT in order {after[0]}: {summary}")
        report(after[2] == before[2] - -(-size // cluster) + -(-old // cluster),
               f"{label}: {case} leaves {after[2]} clusters free, {before[2]} before")

    def refused(arguments, phrase, case, changed_data=False, read_only=False):
        before, entries, raw = clusters_in_order(image), tool.tree(image), image.read_bytes()
        result = tool.run(image, *arguments, read_only=read_only)
        error = result.stderr.decode().strip()
        report(result.returncode == 1 and phrase in error and clusters_in_order(image) == before
               and tool.tree(image) == entries and (changed_data or image.read_bytes() == raw),
               f"{label}: {case} is refused and the old files stay: {error}")

    for command, path, size in (("mkdir", "SUB", None), ("write", "SUB/OLD.BIN", cluster * 3 + 100),
                                ("write", "PLAIN.TXT", 40), ("write", "LOCKED.TXT", 40)):
        result = tool.run(image, command, path, *([] if size is None else [data(size)]))
        report(result.returncode == 0, f"{label}: prepares {path} {result.stderr.decode().strip()}")
    replaced("sub/old.bin", 17, "a shorter file")
    replaced("SUB/OLD.BIN", cluster * 5 + 7, "a longer file")
    replaced("SUB/OLD.BIN", cluster * 5 + 7, "a file of the same size")
    replaced("SUB/OLD.BIN", cluster * 2, "a file of whole clusters")
    replaced("SUB/OLD.BIN", 0, "an empty file")
    replaced("SUB/OLD.BIN", cluster * 4 + 1, "a file over an empty one")
    replaced("SUB/NEW.BIN", cluster + 1, "a missing name")
    replaced("Long name.txt", 30, "a name that DOS cannot hold", "LONG_N~1.TXT")
    patch("PLAIN.TXT", 11, b"\x22")
    replaced("PLAIN.TXT", cluster + 9, "a hidden file", attributes="-H-A")

    data(cluster * 4)
    refused(["write", "SUB/OLD.BIN", source], "exists already", "a write without replace")
    refused(["replace", "SUB/OLD.BIN", source], "open for reading only", "a replace in a read-only image", read_only=True)
    refused(["replace", "SUB", source], "is a folder", "a folder")
    refused(["replace", "NONE/OLD.BIN", source], "does not exist", "a missing folder")
    for stop in (0, 10, cluster * 2 + 100):
        refused(["replace", "SUB/OLD.BIN", source, stop], "stopped before its end. Nothing was written.",
                f"a source that breaks after {stop} bytes", changed_data=True)
    for attributes in (b"\x21", b"\x24"):
        patch("LOCKED.TXT", 11, attributes)
        refused(["replace", "LOCKED.TXT", source], "read-only or a system file", f"attribute {attributes[0]:02X}")
    first = patch("PLAIN.TXT", 11, b"\x20")
    sound = image.read_bytes()
    broken = bytearray(sound)
    volume = Volume(image)
    volume.put(broken, first, volume.clusters + 5)
    image.write_bytes(broken)
    result = tool.run(image, "replace", "PLAIN.TXT", source)
    report(result.returncode == 1 and b"broken cluster chain" in result.stderr and image.read_bytes() == broken,
           f"{label}: a file with a broken chain is refused and stays: {result.stderr.decode().strip()}")
    image.write_bytes(sound)

    free = clusters_in_order(image)[2]
    data((free + 1) * cluster)
    refused(["replace", "SUB/OLD.BIN", source], "The disk is full. Nothing was written.", "a file larger than the free space",
            changed_data=True)
    result = tool.run(image, "write", "FILL.BIN", data((free - 2) * cluster))
    report(result.returncode == 0, f"{label}: fills the disk up to 2 clusters {result.stderr.decode().strip()}")
    data(cluster * 3)
    refused(["replace", "SUB/OLD.BIN", source], "The disk is full. Nothing was written.", "a file without room for both copies",
            changed_data=True)
    replaced("SUB/OLD.BIN", cluster * 2, "a file that takes the last free clusters")


def corrupt(source, target, change):
    data = bytearray(source.read_bytes())
    change(data)
    target.write_bytes(data)


def chain(volume, data, first):
    clusters = [first]
    while len(clusters) < volume.clusters:
        following = volume.get(data, clusters[-1])
        if following >= (0xFF8 if volume.bits == 12 else 0xFFF8):
            break
        clusters.append(following)
    return clusters


def expect_sentence(tool, image, arguments, phrase, label):
    result = tool.run(image, *arguments, timeout=20)
    if result is None:
        return report(False, f"{label}: {' '.join(arguments)} did not end within 20 seconds")
    error = result.stderr.decode()
    clean = not any(word in error for word in SANITIZER)
    phrases = phrase if isinstance(phrase, tuple) else (phrase,)
    return report(result.returncode == 1 and any(p in error for p in phrases) and clean and error.count("\n") == 1,
                  f"{label}: {' '.join(arguments)} ends with: {error.strip()}")


def check_torn(tool, base_image, written, work, label):
    volume = Volume(base_image)
    data = bytearray(Path(base_image).read_bytes())
    entries = tool.tree(base_image)
    files = sorted((size, path) for path, (folder, size, *_) in entries.items()
                   if not folder and "/" not in path and size > 4 * volume.cluster)
    big = files[-1][1]
    small = files[0][1]
    big_entry = volume.root_entry(data, f"{big.split('.')[0]:<8}{big.split('.')[1] if '.' in big else '':<3}".encode())
    small_entry = volume.root_entry(data, f"{small.split('.')[0]:<8}{small.split('.')[1] if '.' in small else '':<3}".encode())
    big_chain = chain(volume, data, struct.unpack_from("<H", data, big_entry + 26)[0])
    small_chain = chain(volume, data, struct.unpack_from("<H", data, small_entry + 26)[0])
    many = bytearray(Path(written).read_bytes())
    many_first = struct.unpack_from("<H", many, volume.root_entry(many, b"MANY       ") + 26)[0]
    t = work / "torn.img"

    corrupt(base_image, t, lambda d: volume.put(d, big_chain[3], big_chain[1]))
    expect_sentence(tool, t, ["read", big], "runs in a loop", f"{label} looped file chain")
    corrupt(written, t, lambda d: volume.put(d, many_first, many_first))
    expect_sentence(tool, t, ["tree"], "runs in a loop", f"{label} looped folder chain")
    corrupt(base_image, t, lambda d: volume.put(d, big_chain[1], volume.clusters + 5))
    expect_sentence(tool, t, ["read", big], "broken cluster chain", f"{label} cluster beyond the end")
    corrupt(base_image, t, lambda d: volume.put(d, big_chain[1], 0))
    expect_sentence(tool, t, ["read", big], "broken cluster chain", f"{label} free cluster inside a chain")
    corrupt(base_image, t, lambda d: struct.pack_into("<I", d, big_entry + 28, len(big_chain) * volume.cluster + 1))
    expect_sentence(tool, t, ["read", big], "ends before its size", f"{label} size larger than the chain")
    corrupt(base_image, t, lambda d: volume.put(d, small_chain[0], big_chain[1]))
    result = tool.run(t, "read", small, timeout=20)
    size = entries[small][1]
    ok = result is not None and not any(w in result.stderr.decode() for w in SANITIZER) and (
        result.returncode == 0 and len(result.stdout) == size or result.returncode == 1 and "ends before" in result.stderr.decode())
    report(ok, f"{label} cross-linked files: {small} reads {len(result.stdout) if result else 0} of {size} bytes, "
           f"never past its size {result and result.stderr.decode().strip()}")
    corrupt(base_image, t, lambda d: d.__setitem__(slice(small_entry, small_entry + 32),
                                                   b"TORN    BIN\x00" + bytes(14) + b"\xff\xff" + b"\xff\xff\xff\x7f"))
    expect_sentence(tool, t, ["read", "TORN.BIN"], "broken cluster chain", f"{label} half written directory entry")
    corrupt(base_image, t, lambda d: d.__setitem__(slice(small_entry, small_entry + 11), bytes(range(1, 12))))
    result = tool.run(t, "tree", timeout=20)
    report(result is not None and result.returncode == 0 and "�" in result.stdout.decode(),
           f"{label} directory entry with control characters is listed with U+FFFD")
    for field, offset, value, phrase in (("bytes per sector 0", 11, b"\0\0", "damaged"),
                                         ("sectors per cluster 3", 13, b"\x03", "damaged"),
                                         ("no FAT copy", 16, b"\0", "damaged"),
                                         ("FAT size 0", 22, b"\0\0", "damaged"),
                                         ("total sectors beyond the image", 19, b"\0\0", ("damaged", "cut off"))):
        def change(d, offset=offset, value=value):
            d[volume.base + offset:volume.base + offset + len(value)] = value
            if field.startswith("total"):
                struct.pack_into("<I", d, volume.base + 32, len(d) // 512 * 4)
        corrupt(base_image, t, change)
        expect_sentence(tool, t, ["tree"], phrase, f"{label} boot sector with {field}")
    shutil.copyfile(base_image, t)
    with open(t, "r+b") as handle:
        handle.truncate(len(data) // 2)
    expect_sentence(tool, t, ["tree"], "is cut off", f"{label} truncated image")
    fuzz(tool, base_image, work, label, volume)


def fuzz(tool, base_image, work, label, volume):
    generator = random.Random(1994)
    t = work / "fuzz.img"
    original = Path(base_image).read_bytes()
    region = (volume.fat, volume.data + 64 * volume.cluster)
    runs = crashes = 0
    for _ in range(60):
        data = bytearray(original)
        for _ in range(generator.randint(1, 24)):
            data[generator.randrange(*region)] = generator.getrandbits(8)
        t.write_bytes(data)
        listed = tool.run(t, "tree", timeout=20)
        results = [listed]
        if listed is not None and listed.returncode == 0:
            names = [line.split("\t")[0] for line in listed.stdout.decode(errors="replace").splitlines()]
            results += [tool.run(t, "read", name, timeout=20) for name in names[:12] if not name.endswith("/")]
        for result in results:
            runs += 1
            if result is None or result.returncode not in (0, 1) or any(w in result.stderr.decode(errors="replace") for w in SANITIZER):
                crashes += 1
    report(crashes == 0, f"{label}: {runs} reads of 60 randomly torn images end with data or a sentence, {crashes} did not")


def check_refusals(tool, work):
    blank = work / "blank.img"
    blank.write_bytes(bytes(1 << 20))
    expect_sentence(tool, blank, ["tree"], "is blank", "blank image")
    extended = bytearray(1 << 20)
    extended[446 + 4] = 0x05
    struct.pack_into("<II", extended, 446 + 8, 63, 2000)
    extended[510:512] = b"\x55\xaa"
    (work / "extended.img").write_bytes(extended)
    expect_sentence(tool, work / "extended.img", ["tree"], "only an extended DOS partition", "extended partition only")
    extended[446 + 4] = 0x83
    (work / "linux.img").write_bytes(extended)
    expect_sentence(tool, work / "linux.img", ["tree"], "no DOS partition", "foreign partition")
    fat32 = work / "fat32.img"
    with open(fat32, "wb") as handle:
        handle.truncate(64 << 20)
    subprocess.run(["newfs_msdos", "-F", "32", "-c", "1", "-s", "131072", "-h", "16", "-u", "63", "-I", "0x20000101", str(fat32)], check=True, capture_output=True)
    expect_sentence(tool, fat32, ["tree"], "uses FAT32", "FAT32 volume")


HOST_IMAGES = (("FreeDOS floppy FAT12", "freedos.img"), ("FreeDOS hard disk FAT16", "freedos-cdrom.img"),
               ("MS-DOS 6.22 hard disk FAT16", "dos/msdos622.img"), ("Windows hard disk FAT16", "windows/wfw311.img"))
HOST_CASES = [f"readers-{index}" for index in range(len(HOST_IMAGES))] + [f"writes-{index}" for index in range(3)] + [f"replace-{index}" for index in range(3)] + ["refusals"]


def host_case(build, case):
    tool = Tool(build / "diskview-tool")
    work = build / "diskview" / "host" / case
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    kind, _, index = case.partition("-")
    if kind == "refusals":
        check_refusals(tool, work)
        return
    label, image = HOST_IMAGES[int(index)]
    image = build / image
    if kind == "readers":
        compare_readers(tool, build, image, work, label)
        return
    if kind == "replace":
        check_replace(tool, image, work, label)
        return
    check_torn(tool, image, check_writes(tool, build, image, work, label), work, label)
    if int(index) == 2:
        expect_refusal(tool, work / f"{label}-written.img", ["delete", "IO.SYS"], "system file", label)


def host(build):
    processes = [(case, subprocess.Popen([sys.executable, "-I", __file__, "host", str(build), case],
                                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True))
                 for case in HOST_CASES]
    global failures
    try:
        for case, process in processes:
            output = process.communicate()[0]
            print(output, end="")
            if process.returncode != 0:
                print(f"FAIL diskview host case {case} ended with {process.returncode}")
                failures += 1
    finally:
        for _, process in processes:
            if process.poll() is None:
                process.terminate()
        for _, process in processes:
            process.wait()


GUEST_NOTE = b"Written by the Guest\r\n"
UMLAUT = b"UMLAUT NAME FOUND\r\n"
REPLACED = b"Replaced by the module\r\n"
MAPPED = b"Mapped by the Exchange disc rule\r\n"


def reference_content():
    generator = random.Random(6)
    return {
        "REF.BIN": bytes(generator.getrandbits(8) for _ in range(70001)),
        "BIG.BIN": bytes(generator.getrandbits(8) for _ in range(200003)),
        "MAKE.BAT": "\r\n".join(["mkdir c:\\guest", "copy a:\\ref.bin c:\\guest\\ref.bin",
                                 "echo Written by the Guest>c:\\guest\\note.txt",
                                 "echo Umlaut>c:\\guest\\öl.txt", "echo Umlaut>c:\\guest\\grüße.txt", ""]).encode("cp850"),
        "UMLAUT.BAT": "type c:\\host\\grüße.txt\r\ntype c:\\guest\\note.txt\r\n".encode("cp850"),
    }


def chkdsk(build, base_image):
    import io
    import zipfile
    result = Tool(build / "diskview-tool").run(base_image, "read", "PACKAGES/BASE/CHKDSK.ZIP", read_only=True)
    if result is None or result.returncode != 0:
        sys.exit(f"FAIL diskview-tool could not read CHKDSK.ZIP from {base_image}")
    with zipfile.ZipFile(io.BytesIO(result.stdout)) as archive:
        return archive.read("BIN/CHKDSK.EXE")


def guest_prepare(build, work, kind):
    base_image = build / ("freedos-cdrom.img" if kind == "freedos" else "dos/msdos622.img")
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    shutil.copyfile(base_image, work / "guest.img")
    content = reference_content()
    if kind == "freedos":
        content["CHKDSK.EXE"] = chkdsk(build, base_image)
    floppy = work / "ref.img"
    with open(floppy, "wb") as handle:
        handle.truncate(1474560)
    subprocess.run(["newfs_msdos", "-f", "1440", "-I", "0x20000101", "-v", "DISKVIEW", str(floppy)],
                   check=True, capture_output=True)
    folder = work / "ref"
    folder.mkdir()
    tool = Tool(build / "diskview-tool")
    for name, data in content.items():
        (folder / name).write_bytes(data)
        result = tool.run(floppy, "write", name, folder / name)
        if result is None or result.returncode != 0:
            sys.exit(f"FAIL diskview-tool could not write {name} to the reference floppy")
    folder = work / "source"
    folder.mkdir()
    for name, data in (("EMPTY.TXT", b""), ("Read me.txt", MAPPED)):
        (folder / name).write_bytes(data)
        os.utime(folder / name, (FIXED_TIME, FIXED_TIME))


def shown(name):
    return "".join(c if " " <= c < "\x7f" else " " for c in name)


def dir_listing(screen):
    entries, free = set(), None
    for line in screen.read_text(errors="replace").splitlines():
        if "bytes free" in line or "Byte frei" in line:
            free = int("".join(c for c in line.split("dir")[-1].split("Verz")[-1] if c.isdigit()))
            continue
        words = line[13:].split()
        if len(line) > 13 and line[8] == " " and words and (words[0] == "<DIR>" or words[0].replace(".", "").replace(",", "").isdigit()):
            base, extension = line[:8].strip(), line[9:12].strip()
            if base in ("", ".", ".."):
                continue
            size = "<DIR>" if words[0] == "<DIR>" else int(words[0].replace(".", "").replace(",", ""))
            entries.add((base, extension, size))
    return entries, free


def tool_listing(tool, image, folder):
    result = tool.run(image, "list", folder)
    entries = set()
    for line in result.stdout.decode().splitlines():
        path, size, attributes, _ = line.split("\t")
        if "H" in attributes or "S" in attributes:
            continue
        name = path.rstrip("/").split("/")[-1]
        base, _, extension = name.partition(".")
        entries.add((shown(base).strip(), shown(extension).strip(), "<DIR>" if path.endswith("/") else int(size)))
    return entries


def compare_dir(tool, image, screen, folder, label):
    listed, free = dir_listing(screen)
    module = tool_listing(tool, image, folder)
    report(listed == module and listed, f"{label}: DIR {folder or 'C:'} in the Guest equals the module listing, "
           f"{len(listed)} entries" + ("" if listed == module else f" differ {sorted(listed ^ module, key=str)[:6]}"))
    return free


def guest_first(build, work, kind):
    tool = Tool(build / "diskview-tool")
    image = work / "guest.img"
    content = reference_content()
    label = f"{kind} Guest wrote"
    compare_dir(tool, image, work / "guest-dir.ppm.txt", "GUEST", label)
    free = compare_dir(tool, image, work / "root-dir.ppm.txt", "", label)
    for path, expected in (("GUEST/REF.BIN", content["REF.BIN"]), ("GUEST/NOTE.TXT", GUEST_NOTE),
                           ("GUEST/ÖL.TXT", b"Umlaut\r\n"), ("guest/öl.txt", b"Umlaut\r\n"),
                           ("GUEST/GRÜßE.TXT", b"Umlaut\r\n")):
        result = tool.read(image, path)
        report(result.returncode == 0 and result.stdout == expected,
               f"{label}: {path} read through the module equals the bytes the Guest wrote {result.stderr.decode().strip()}")
    volume = Volume(image)
    s = work / "source"
    (s / "BIG.BIN").write_bytes(content["BIG.BIN"])
    (s / "OLD.BIN").write_bytes(content["BIG.BIN"][::-1] + MAPPED * 1000)
    (s / "NOTE.TXT").write_bytes(REPLACED)
    (s / "Grüße.txt").write_bytes(UMLAUT)
    expect_stored(tool, image, ["mkdir", "host"], "HOST", label)
    expect_stored(tool, image, ["write", "HOST/big.bin", s / "OLD.BIN"], "BIG.BIN", label)
    expect_stored(tool, image, ["replace", "HOST/big.bin", s / "BIG.BIN"], "BIG.BIN", label)
    expect_stored(tool, image, ["replace", "GUEST/NOTE.TXT", s / "NOTE.TXT"], "NOTE.TXT", label)
    expect_stored(tool, image, ["write", "HOST/EMPTY.TXT", s / "EMPTY.TXT"], "EMPTY.TXT", label)
    expect_stored(tool, image, ["write", "HOST/Read me.txt", s / "Read me.txt"], "READ_M~1.TXT", label)
    expect_stored(tool, image, ["write", "HOST/Grüße.txt", s / "Grüße.txt"], "GRÜßE.TXT", label)
    sizes = [len(content["BIG.BIN"]), 0, len(MAPPED), len(UMLAUT)]
    clusters = 1 + sum(-(-size // volume.cluster) for size in sizes)
    copies = volume.copies(image)
    report(all(copy == copies[0] for copy in copies), f"{label}: all {len(copies)} FAT copies are equal after the module wrote")
    (work / "expected-free.txt").write_text(f"{free - clusters * volume.cluster}\n")
    print(f"     diskview {label}: DOS reported {free} bytes free, expects {clusters} clusters of {volume.cluster} fewer")


def guest_second(build, work, kind):
    tool = Tool(build / "diskview-tool")
    image = work / "guest.img"
    label = f"{kind} module wrote"
    compare_dir(tool, image, work / "host-dir.ppm.txt", "HOST", label)
    read = (work / "host-read.ppm.txt").read_text(errors="replace").splitlines()
    same = "No differences" if kind == "freedos" else "FC: Keine Unterschiede gefunden"
    for wanted in (same, MAPPED.decode().strip(), UMLAUT.decode().strip(), REPLACED.decode().strip()):
        report(any(line.strip() == wanted for line in read), f"{label}: the Guest shows the line {wanted!r}")
    free = dir_listing(work / "root-after.ppm.txt")[1]
    expected = int((work / "expected-free.txt").read_text())
    report(free == expected, f"{label}: DOS reports {free} bytes free, {expected} expected")
    lines = (work / "chkdsk.ppm.txt").read_text(errors="replace").splitlines()
    report("CHKDSK_OK" in lines, f"{label}: CHKDSK in the Guest exits with errorlevel 0")
    complaints = [line for line in lines if line.startswith("\\")]
    host = [line for line in complaints if line.startswith("\\HOST\\")]
    twins = all(line.replace("\\HOST\\", "\\GUEST\\", 1) in complaints for line in host)
    report(twins and len(complaints) == 2 * len(host),
           f"{label}: every CHKDSK remark on a file the module wrote is made on its twin the Guest wrote too: {complaints}")
    if kind == "msdos":
        scandisk = (work / "scandisk.ppm.txt").read_text(errors="replace").splitlines()
        report("SCANDISK_OK" in scandisk, f"{label}: SCANDISK /CHECKONLY in the Guest exits with errorlevel 0")


def main():
    if len(sys.argv) < 3:
        sys.exit("Usage: diskview-check.py host BUILD [CASE] | guest-prepare|guest-first|guest-second BUILD WORK freedos|msdos")
    build = Path(sys.argv[2]).resolve()
    stages = {"guest-prepare": guest_prepare, "guest-first": guest_first, "guest-second": guest_second}
    if sys.argv[1] == "host" and len(sys.argv) == 3:
        host(build)
    elif sys.argv[1] == "host" and len(sys.argv) == 4 and sys.argv[3] in HOST_CASES:
        host_case(build, sys.argv[3])
    elif sys.argv[1] in stages and len(sys.argv) == 5:
        stages[sys.argv[1]](build, Path(sys.argv[3]).resolve(), sys.argv[4])
    else:
        sys.exit(f"Unknown step {sys.argv[1]}")
    return 1 if failures else 0


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda number, frame: sys.exit(128 + number))
    sys.exit(main())
