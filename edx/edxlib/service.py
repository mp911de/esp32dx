import fcntl
import hashlib
import http.client
import json
import os
import re
import tempfile
import time
import zlib
from dataclasses import dataclass
from pathlib import Path
from urllib.parse import quote, urlencode

CHUNK = 65536
PART = 256 << 10
BUSY_SECONDS = 10
CONTINUES = (None, 408, 422, 429, 503)


class Error(Exception):
    def __init__(self, message, code=2, **details):
        super().__init__(message)
        self.code = code
        self.details = details


@dataclass(frozen=True)
class Target:
    host: str
    port: int = 80

    @classmethod
    def parse(cls, text):
        match = re.fullmatch(r"([a-zA-Z0-9._-]+)(?::([0-9]{1,5}))?", text or "")
        if not match or not 1 <= int(match[2] or 80) <= 65535:
            raise Error("Specify --target HOST[:PORT] or set EDX_TARGET.")
        return cls(match[1], int(match[2] or 80))


def remaining(deadline):
    if deadline is None:
        return 30
    left = deadline - time.monotonic()
    if left <= 0:
        raise Error("Deadline expired.", 5)
    return left


class Client:
    def __init__(self, target, progress=None, notice=None):
        self.target = target
        self.progress = progress
        self.notice = notice

    def _request(self, route, method="GET", *, source=None, deadline=None, **options):
        limit = None
        while True:
            try:
                return self._send(route, method, source=source, deadline=deadline, **options)
            except Error as exc:
                if exc.details.get("http_status") != 429:
                    raise
                now = time.monotonic()
                if limit is None:
                    limit = now + BUSY_SECONDS
                    if self.notice:
                        self.notice(f"The Device is busy. Waiting up to {BUSY_SECONDS} seconds.")
                if now >= limit:
                    exc.args = ("The Device is busy with other transfers. Nothing was changed.",)
                    raise
                pause = min(exc.details["retry_after"], limit - now)
                time.sleep(pause if deadline is None else min(pause, remaining(deadline)))
                if source is not None:
                    source.seek(0)

    def _send(self, route, method, *, query=None, headers=None, source=None, part=None, confirm="size", check=None,
              receive=None, deadline=None, settled=False, connection=None):
        path = "/api/v1/" + quote(route)
        if query:
            path += "?" + urlencode(query, safe="/,", quote_via=quote)
        if route.startswith("files/"):
            route = "files"
        headers = {name: value.encode() for name, value in (headers or {}).items()}
        keep = connection is not None
        connection = connection or self._connection()
        connection.timeout = remaining(deadline)
        phase = "connect"
        count = 0
        done = False
        try:
            if connection.sock is None:
                connection.connect()
            else:
                connection.sock.settimeout(connection.timeout)
            phase = "request"
            if source is not None:
                size = os.fstat(source.fileno()).st_size
                connection.putrequest(method, path)
                connection.putheader("Content-Length", str(size))
                for header in headers.items():
                    connection.putheader(*header)
                connection.endheaders()
                phase = "upload"
                try:
                    while count < size:
                        chunk = source.read(min(size - count, CHUNK))
                        if not chunk:
                            raise Error("Source shortened during upload.", 4, phase=phase, bytes=count)
                        connection.send(chunk)
                        count += len(chunk)
                        if self.progress:
                            self.progress(count)
                except BrokenPipeError:
                    pass
            else:
                connection.request(method, path, part, headers)
            phase = "reply"
            with connection.getresponse() as reply:
                if not 200 <= reply.status < 300:
                    reason = reply.read(2048).decode(errors="replace").strip()
                    details = {"http_status": reply.status, "phase": phase, "bytes": count}
                    if reply.status == 429:
                        after = reply.getheader("Retry-After", "")
                        details["retry_after"] = max(1, int(after)) if after.isdecimal() else 1
                    raise Error(f"{route} returned HTTP {reply.status}. {reason}", 3 if reply.status < 500 else 4, **details)
                if check:
                    check(reply)
                if receive is None:
                    data = reply.read()
                    if route == "screen.txt":
                        return data.decode(errors="replace")
                    result = json.loads(data)
                    if not isinstance(result, dict):
                        raise ValueError("Expected a JSON object")
                    done = True
                    if source is not None:
                        if count != size or result.get("ok") is not True:
                            raise ValueError("Unconfirmed upload")
                        if confirm == "size" and result.get("size") != size:
                            raise ValueError("Unconfirmed upload length")
                        if confirm == "name" and not result.get("name"):
                            raise ValueError("Unconfirmed DOS name")
                    return result
                phase = "download"
                expected = reply.length
                sink = receive(reply)
                while chunk := reply.read(CHUNK):
                    if sink.write(chunk) != len(chunk):
                        raise OSError("The destination is full.")
                    count += len(chunk)
                    if self.progress:
                        self.progress(count)
                if expected is not None and expected != count:
                    raise ValueError(f"Expected {expected} bytes, received {count}")
                return count
        except (OSError, ValueError, http.client.HTTPException, KeyboardInterrupt) as exc:
            unknown = method != "GET" and phase != "connect" and not settled
            message = f"{route} {phase} failed. {exc or 'Interrupted'}"
            if unknown:
                message += " Outcome unknown. Inspect the target before retrying."
            code = 130 if isinstance(exc, KeyboardInterrupt) else 4
            raise Error(message, code, phase=phase, bytes=count, outcome_unknown=unknown) from exc
        finally:
            if not keep or not done:
                connection.close()

    def _connection(self):
        return http.client.HTTPConnection(self.target.host, self.target.port)

    def status(self, deadline=None):
        return self._request("status", deadline=deadline)

    def images(self):
        data = self._request("images")
        return {"selected": data["active"], "images": data["images"]}

    def reset(self):
        self._request("guest/reset", "POST")
        return {"reset": True}

    def select(self, name):
        self._request("images/active", "POST", query={"name": name})
        return {"selected": name, "applies": "next Guest reset"}

    def create_image(self, name, mib):
        return self._request("images", "POST", query={"name": name, "size_mb": mib},
                             deadline=time.monotonic() + 30 + 6 * mib)

    def change_disc(self, path, expected, deadline):
        return self._change_drive("cdrom", {"path": path} if path else None,
                                  None if expected is None else expected or "empty", deadline)

    def change_floppy(self, mount, expected, deadline):
        query = mount and {"path": mount.source.path, "read_write": int(mount.read_write), "fork": int(mount.fork)}
        return self._change_drive("floppy", query, expected, deadline)

    def _change_drive(self, drive, query, expected, deadline):
        headers = None if expected is None else {"If-Match": f'"{expected}"'}
        return self._request("guest/drives/" + drive, "PUT" if query else "DELETE", query=query, headers=headers,
                             deadline=deadline)

    def make_folder(self, path):
        return self._request("files" + path, "MKCOL")

    def delete(self, path):
        return self._request("files" + path, "DELETE")

    def listing(self, remote):
        return self._request(_route(remote), check=_folder)

    def folder_exists(self, remote):
        try:
            self.listing(remote)
        except Error as exc:
            if exc.details.get("http_status") == 404:
                return False
            raise
        return True

    def upload(self, remote, local, replace=False):
        if not local.is_file():
            raise Error(f"Expected a regular file at {local}.")
        route = _route(remote)
        headers = {} if replace else {"If-None-Match": "*"}
        with local.open("rb") as source:
            size = os.fstat(source.fileno()).st_size
            part = self.status().get("upload_part") if size > PART else None
            result = (self._upload_parts(route, headers, source, size, part, remote) if part
                      else self._request(route, "PUT", headers=headers, source=source,
                                         confirm="name" if remote.image else "size"))
        return {**result, "path": remote.path}

    def _upload_parts(self, route, headers, source, size, part, remote):
        before = os.fstat(source.fileno())
        digest = hashlib.file_digest(source, "sha256").hexdigest()
        name = json.dumps([remote.image, remote.path, size, digest]).encode()
        query = {"id": hashlib.sha256(name).hexdigest()[:16]}
        offset = 0
        connection = self._connection()
        try:
            offset = self._request(route, "PUT", query=query, headers={**headers, "Content-Range": f"bytes */{size}"},
                                   part=b"", settled=True, connection=connection)["offset"]
            while True:
                source.seek(offset)
                data = source.read(part)
                after = os.fstat(source.fileno())
                end = offset + len(data)
                last = end == size
                if (len(data) != min(part, size - offset)
                        or (after.st_size, after.st_mtime_ns) != (size, before.st_mtime_ns)):
                    raise Error("The local file changed during the upload. Nothing was changed. Start the command again.", 3)
                deadline = time.monotonic() + 30 + 6 * size // (1 << 20) if last and remote.image else None
                result = self._request(route, "PUT", part=data, settled=not last, deadline=deadline,
                                       connection=connection,
                                       query={**query, "crc": f"{zlib.crc32(data):08x}"},
                                       headers={**headers, "Content-Range": f"bytes {offset}-{end - 1}/{size}"})
                if last:
                    if (result.get("complete") is not True or result.get("size") != size
                            or remote.image and not result.get("name")):
                        raise Error("The Device did not confirm the upload. Inspect the target.", 4, outcome_unknown=True)
                    return {key: result[key] for key in ("ok", "size", "name") if result.get(key)}
                if result.get("offset") != end:
                    raise Error("The Device confirmed an unexpected offset.", 4)
                offset = end
                if self.progress:
                    self.progress(offset)
        except Error as exc:
            status = exc.details.get("http_status")
            changed = status is None and exc.code == 3
            if offset and status in CONTINUES and not changed and not exc.details.get("outcome_unknown"):
                text = "The Device is busy with other transfers." if status == 429 else str(exc)
                exc.args = (f"{text} {offset:,} of {size:,} bytes are stored for 10 minutes. The same command continues.",)
                exc.details["stored"] = offset
            raise
        finally:
            connection.close()

    def download(self, remote, destination):
        if not isinstance(destination, (str, Path)):
            count = self._request(_route(remote), check=_file, receive=lambda reply: destination)
            return {"bytes": count, "path": "-"}
        path = Path(destination)
        _vacant(path)
        name = json.dumps([self.target.host, self.target.port, remote.image, remote.path, path.name]).encode()
        partial = path.with_name(f".edx-{hashlib.sha256(name).hexdigest()[:16]}.part")
        with open(partial, "ab", buffering=0, opener=_private) as file:
            try:
                fcntl.flock(file, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                raise Error(f"Another download to {path} is running.", 3) from None
            return self._download_parts(remote, path, partial, file)

    def _download_parts(self, remote, path, partial, file):
        tag = partial.with_suffix(".etag")
        total = None
        finished = False

        def stored():
            return os.fstat(file.fileno()).st_size

        def resumable():
            etag = tag.read_text(encoding="utf-8") if stored() and tag.exists() else ""
            return etag if etag.startswith('"') else ""

        def receive(reply):
            nonlocal total
            if reply.status == 206:
                total = stored() + (reply.length or 0)
                if reply.getheader("Content-Range") != f"bytes {stored()}-{total - 1}/{total}":
                    file.truncate(0)
                    raise ValueError("Unexpected Content-Range")
            else:
                file.truncate(0)
                tag.write_text(reply.getheader("ETag") or "", encoding="utf-8")
                total = reply.length
            return file

        try:
            _vacant(path)
            etag = resumable()
            if not etag:
                file.truncate(0)
            headers = {"Range": f"bytes={stored()}-", "If-Range": etag} if etag else None
            try:
                self._request(_route(remote), headers=headers, check=_file, receive=receive)
            except Error as exc:
                if exc.details.get("http_status") != 416:
                    raise
                file.truncate(0)
                self._request(_route(remote), check=_file, receive=receive)
            finished = True
            size = stored()
            _publish(partial, path)
            return {"bytes": size, "path": str(path)}
        except Error as exc:
            if not finished and not os.path.lexists(path):
                if exc.details.get("http_status") == 404 or not resumable():
                    file.truncate(0)
                if stored():
                    amount = f"{stored():,} of {total:,}" if total else f"{stored():,}"
                    exc.args = (f"{exc} {amount} bytes are kept in {partial}. The same command continues.",)
                    exc.details["stored"] = stored()
            raise
        finally:
            if finished or not resumable():
                partial.unlink(missing_ok=True)
                tag.unlink(missing_ok=True)

    def screenshot(self, destination):
        if not isinstance(destination, (str, Path)):
            return {"bytes": self._request("screen.jpg", receive=lambda reply: destination), "path": "-"}
        path = Path(destination)
        _vacant(path)
        with tempfile.NamedTemporaryFile(dir=path.parent) as temp:
            count = self._request("screen.jpg", receive=lambda reply: temp)
            temp.flush()
            _publish(temp.name, path)
        return {"bytes": count, "path": str(path)}

    def screen_text(self, deadline):
        return self._request("screen.txt", deadline=deadline)

    def probe(self, rectangles, deadline):
        coords = [n for rect in rectangles for n in rect] or [0, 0, 1, 1]
        try:
            return self._request("screen/probe", query={"spots": ",".join(map(str, coords))}, deadline=deadline)
        except Error as exc:
            if exc.details.get("http_status") == 400 and "outside the picture" in str(exc):
                return {"error": str(exc)}
            raise

    def session(self, action, owner, deadline):
        method = {"acquire": "POST", "renew": "PUT", "release": "DELETE"}[action]
        return self._request("input/session", method, query={"owner": owner} if owner else None, deadline=deadline)

    def send_input(self, owner, kind, params, deadline):
        return self._request("input/" + kind, "POST", query={**params, "owner": owner}, deadline=deadline)


def _route(remote):
    return "files" + remote.image + remote.path


def _is_file(reply):
    return any(reply.getheader(name) for name in ("ETag", "Content-Disposition"))


def _folder(reply):
    if _is_file(reply):
        raise Error("files returned HTTP 404. No folder has this path.", 3, http_status=404, phase="reply", bytes=0)


def _file(reply):
    if not _is_file(reply):
        raise Error("files returned HTTP 404. No file has this path.", 3, http_status=404, phase="reply", bytes=0)


def _private(path, flags):
    return os.open(path, flags, 0o600)


def _vacant(path):
    if os.path.lexists(path):
        raise Error(f"{path} already exists.", 3)


def _publish(source, path):
    try:
        os.link(source, path)
    except FileExistsError:
        raise Error(f"{path} already exists.", 3) from None
