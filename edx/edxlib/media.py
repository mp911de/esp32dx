import os
import re
import shutil
import struct
import subprocess
import tempfile
import time
from dataclasses import dataclass
from pathlib import Path, PurePosixPath

from .service import Error


def image_name(name):
    if not re.fullmatch(r"[a-zA-Z0-9_-][a-zA-Z0-9_.-]{0,58}\.img", name):
        raise Error("Use a Disk image name like work.img, at most 63 characters.")
    return name


def relative(path):
    if path == "":
        return ""
    if any(not part or part.startswith(".") or part.casefold() in ("esp386.tmp", "esp386.bak")
           or part.endswith((" ", ".")) for part in path.split("/")) or re.search(r"[\\:\x00-\x1f]", path):
        raise Error(f"Invalid remote path {path!r}.")
    return path


@dataclass(frozen=True)
class Remote:
    path: str
    image: str = ""

    @classmethod
    def storage(cls, name):
        if name.startswith("//") or "edxwork" in name.casefold().split("/"):
            raise Error(f"Invalid SD path {name!r}.")
        return cls("/" + relative(name.removeprefix("/").removesuffix("/")))

    @classmethod
    def disc(cls, name):
        return cls(("/discs/" + relative(name)).rstrip("/"))

    @classmethod
    def disk(cls, name):
        return cls("/images/" + image_name(name))

    @classmethod
    def guest(cls, name, path):
        if not path.startswith("/"):
            raise Error("Guest paths must start with /.")
        return cls("/" + relative(path[1:]), "/images/" + image_name(name))


def status(client):
    result = client.status()
    result["selected"] = client.images()["selected"] if result.get("storage", {}).get("available") else None
    return result


def transfer_path(scope, name, image=None, local=None):
    if local is not None:
        if not name:
            name = ("/" if scope == "file" and name is None else "") + local.name
        elif scope != "hdd" and name.endswith("/"):
            name += local.name
    if scope == "hdd":
        return Remote.disk(name)
    if scope == "storage":
        remote = Remote.storage(name)
        if remote.path == "/":
            raise Error("Specify a file below the SD root.")
        return remote
    return Remote.guest(image, name) if scope == "file" else Remote.disc(name)


def download(client, remote, destination):
    name = PurePosixPath(remote.path).name
    if destination is None or isinstance(destination, (str, Path)):
        destination = Path(destination or name)
        if destination.is_dir():
            destination /= name
    return client.download(remote, destination)


def format_fat(path, mib):
    if not 4 <= mib <= 504:
        raise Error("FAT16 requires 4 to 504 MiB with this disk geometry.")
    size = mib * 1024 * 1024
    heads, track = 16, 63
    cylinders = size // (512 * track * heads)
    end = cylinders - 1
    sectors = cylinders * heads * track - track
    cluster = next(c for c in (1, 2, 4, 8, 16, 32) if sectors // c < 65525)
    volume = path.with_suffix(".fat")
    with volume.open("xb") as f:
        f.truncate(sectors * 512)
    command = ["/sbin/newfs_msdos", "-F", "16", "-S", "512", "-v", "EDX", "-s", str(sectors),
               "-h", str(heads), "-u", str(track), "-c", str(cluster), "-o", str(track), str(volume)]
    result = subprocess.run(command, check=False, capture_output=True, text=True)
    if result.returncode:
        raise Error(f"FAT16 formatting failed. {result.stderr.strip()}", 4)
    with path.open("xb") as disk, volume.open("rb") as source:
        boot = source.read(512)
        length = int.from_bytes(boot[19:21], "little") or int.from_bytes(boot[32:36], "little")
        if (length != sectors or int.from_bytes(boot[28:32], "little") != track
                or boot[54:62] != b"FAT16   " or boot[510:] != b"\x55\xaa"):
            raise Error("Unexpected FAT16 partition geometry.", 4)
        source.seek(0)
        disk.truncate(size)
        disk.seek(446)
        disk.write(struct.pack("<8BII", 0, 1, 1, 0, 6 if mib > 32 else 4, heads - 1,
                               track | (end >> 8) << 6, end & 255, track, sectors))
        disk.seek(510)
        disk.write(b"\x55\xaa")
        disk.seek(track * 512)
        shutil.copyfileobj(source, disk)


def create(client, name, mib, fat):
    dest = Remote.disk(name)
    if not 1 <= mib <= 2047:
        raise Error("Size must be 1 to 2047 MiB.")
    if not fat:
        return client.create_image(name, mib)
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "disk.img"
        format_fat(path, mib)
        return {**client.upload(dest, path), "name": name, "format": "FAT16"}


@dataclass(frozen=True)
class Mount:
    source: Remote
    read_write: bool = False
    fork: bool = False


def floppy_state(client, deadline):
    state = client.status(deadline)["system"].get("floppy")
    if (not isinstance(state, dict) or not isinstance(state.get("revision"), str) or not state["revision"]
            or not isinstance(state.get("pending"), bool) or state.get("outcome") not in ("ok", "failed")
            or not isinstance(state.get("error"), str) or not isinstance(state.get("read_write"), bool)
            or not isinstance(state.get("fork"), bool)
            or any(key not in state or state[key] is not None and not isinstance(state[key], str)
                   for key in ("source", "backing"))):
        raise Error("This target cannot confirm Drive A changes.", 3)
    return state


def change_floppy(client, mount, deadline=None):
    if deadline is None:
        deadline = time.monotonic() + 60
    before = floppy_state(client, deadline)
    if before["pending"]:
        raise Error("Drive A is changing. Check edx status.", 3, floppy=before)
    reply = client.change_floppy(mount, before["revision"], deadline)
    revision = reply.get("revision")
    if reply.get("ok") is not True or not isinstance(revision, str) or not revision or revision == before["revision"]:
        raise Error("Drive A change has no valid receipt. Check edx status.", 4, outcome_unknown=True)
    try:
        while True:
            state = floppy_state(client, deadline)
            left = deadline - time.monotonic()
            if left <= 0:
                raise Error("Deadline expired.", 5)
            if state["revision"] != revision or not state["pending"]:
                break
            time.sleep(min(0.1, left))
    except (Error, KeyboardInterrupt) as exc:
        code = exc.code if isinstance(exc, Error) else 130
        raise Error(f"Drive A change unconfirmed. Check edx status. {exc}", code,
                    outcome_unknown=True, revision=revision) from exc
    if state["revision"] != revision:
        raise Error("Drive A change superseded. Check edx status.", 3, floppy=state,
                    outcome_unknown=True, revision=revision)
    if state["outcome"] == "failed":
        source = state["source"]
        current = "external" if source is None else source or "empty"
        raise Error(f"{state['error']} Drive A remains {current}.", 3, floppy=state)
    if mount is None:
        matches = state["source"] == state["backing"] == ""
    else:
        matches = (state["source"] == mount.source.path and state["fork"] == mount.fork
                   and state["read_write"] == mount.read_write and state["backing"]
                   and (state["backing"] != state["source"]) == mount.fork)
    if not matches:
        raise Error("Drive A differs from the requested medium. Check edx status.", 4,
                    outcome_unknown=True, floppy=state)
    return {"floppy": state}


def inserted(client, deadline=None):
    value = client.status(deadline)["system"].get("cdrom")
    if not isinstance(value, str):
        raise Error("Cannot determine the inserted disc.", 3)
    return value


def mount(client, path, expected=None):
    if path == "/discs":
        raise Error("Specify an ISO or folder inside /discs.")
    deadline = time.monotonic() + 10
    client.change_disc(path, expected, deadline)
    actual = None
    while True:
        try:
            actual = inserted(client, deadline)
        except Error as exc:
            if exc.code != 5 and time.monotonic() < deadline:
                raise
            break
        left = deadline - time.monotonic()
        if left <= 0:
            break
        if actual == path:
            return {"cdrom": actual}
        time.sleep(min(0.1, left))
    raise Error(f"Disc change unconfirmed. Expected {path!r}, observed {actual!r}.", 5,
                expected=path, observed=actual, outcome_unknown=True)


def drive(path):
    return re.fullmatch(r"([CcDd]):/(.*)", path)


def exchange(client, folder):
    if not folder.startswith("/discs/") or folder == "/discs/":
        raise Error("No Exchange disc folder is mounted.", 3)
    root = Remote.disc(folder.removeprefix("/discs/"))
    if not client.folder_exists(root):
        raise Error(f"{folder} is not an Exchange disc folder. Eject an ISO before writing D:/.", 3)
    return root


def resolve(client, ref):
    letter, path = ref.groups()
    path = relative(path.rstrip("/"))
    if letter.upper() == "C":
        name = client.status()["system"].get("attached")
        if not name:
            raise Error("No confirmed attached disk. Use hdd file with an explicit image name.", 3)
        return Remote.guest(name, "/" + path)
    root = exchange(client, inserted(client))
    return Remote(str(PurePosixPath(root.path) / path))


def ensure_folder(client, path):
    if not client.folder_exists(Remote(path)):
        client.make_folder(path)


def store(client, local, remote):
    for parent in reversed(PurePosixPath(remote.path).parents[:-1]):
        ensure_folder(client, str(parent))
    return client.upload(remote, local, True)


def copy_exchange(client, local, path, recursive, force):
    if local.is_symlink() or not (local.is_file() or local.is_dir() and recursive):
        raise Error("Use a regular file or -r with a directory.")
    directory = local.is_dir()
    if not path or path.endswith("/"):
        path += local.name or local.resolve().name
    path = relative(path)
    entries = [(local, path)]
    if directory:
        for root, dirs, files in os.walk(local, onerror=raise_io):
            for name in sorted(dirs + files):
                child = Path(root) / name
                if child.is_symlink() or not (child.is_file() or child.is_dir()):
                    raise Error(f"Cannot copy {child}. Use only regular files and directories.")
                entries.append((child, relative(path + "/" + child.relative_to(local).as_posix())))
    current = inserted(client)
    folder = current or "/discs/exchange"
    if current:
        exchange(client, current)
        mount(client, "", expected=current)
    else:
        ensure_folder(client, folder)
    count = 0
    try:
        for source, dest in entries:
            target = folder + "/" + dest
            if source.is_dir():
                ensure_folder(client, target)
            else:
                client.upload(Remote(target), source, force)
                count += 1
    except (Error, OSError, KeyboardInterrupt) as exc:
        failure = exc if isinstance(exc, Error) else Error(str(exc) or "Interrupted.", 130 if isinstance(exc, KeyboardInterrupt) else 4)
        failure.details.update(copied=count, failed=dest, folder=folder)
        failure.args = (f"Copied {count} files to {folder}. Failed at {dest}. {failure}",)
        if current:
            try:
                mount(client, folder, expected="")
            except Error as recovery:
                failure.details["remount_error"] = str(recovery)
                failure.args = (f"{failure} Remount failed. {recovery}",)
        raise failure
    try:
        mount(client, folder, expected="")
    except Error as exc:
        exc.details.update(copied=count, folder=folder)
        exc.args = (f"Copied {count} files to {folder}. {exc}",)
        raise
    return {"cdrom": folder, "path": path, "copied": count}


def raise_io(error):
    raise error


def copy(client, source, destination, recursive, force=False):
    src = drive(source)
    dst = drive(destination) if isinstance(destination, str) else None
    if bool(src) == bool(dst):
        raise Error("Use one host path and one C:/ or D:/ path.")
    if dst and dst[1].upper() == "D":
        return copy_exchange(client, Path(source), dst[2], recursive, force)
    if recursive:
        raise Error("Use -r only when copying a directory to D:/.")
    if force:
        raise Error("Use --force only when copying to D:/.")
    if src:
        return download(client, resolve(client, src), destination)
    raise Error("C:/ is read-only. Use hdd file upload with an inactive image.", 3)
