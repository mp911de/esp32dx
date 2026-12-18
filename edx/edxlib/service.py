import http.client
import json
import os
import re
import tempfile
import time
from dataclasses import dataclass
from pathlib import Path
from urllib.parse import quote, urlencode

CHUNK = 65536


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
    def __init__(self, target, progress=None):
        self.target = target
        self.progress = progress

    def _request(self, route, method="GET", *, query=None, source=None, sink=None, deadline=None):
        path = "/api/v1/" + route
        if query:
            path += "?" + urlencode(query, safe="/,", quote_via=quote)
        connection = http.client.HTTPConnection(self.target.host, self.target.port, timeout=remaining(deadline))
        phase = "connect"
        count = 0
        try:
            connection.connect()
            phase = "request"
            if source is not None:
                size = os.fstat(source.fileno()).st_size
                connection.putrequest(method, path)
                connection.putheader("Content-Length", str(size))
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
                connection.request(method, path)
            phase = "reply"
            with connection.getresponse() as reply:
                if not 200 <= reply.status < 300:
                    reason = reply.read(2048).decode(errors="replace").strip()
                    raise Error(f"{route} returned HTTP {reply.status}. {reason}", 3 if reply.status < 500 else 4,
                                http_status=reply.status, phase=phase, bytes=count)
                if sink is None:
                    data = reply.read()
                    if route == "screen.txt":
                        return data.decode(errors="replace")
                    result = json.loads(data)
                    if not isinstance(result, dict):
                        raise ValueError("Expected a JSON object")
                    if source is not None:
                        if count != size or result.get("ok") is not True:
                            raise ValueError("Unconfirmed upload")
                        if route in ("files/create", "files/content") and result.get("size") != size:
                            raise ValueError("Unconfirmed upload length")
                        if route == "image/content" and not result.get("name"):
                            raise ValueError("Unconfirmed DOS name")
                    return result
                phase = "download"
                expected = reply.length
                while chunk := reply.read(CHUNK):
                    sink.write(chunk)
                    count += len(chunk)
                    if self.progress:
                        self.progress(count)
                if expected is not None and expected != count:
                    raise ValueError(f"Expected {expected} bytes, received {count}")
                return count
        except (OSError, ValueError, http.client.HTTPException, KeyboardInterrupt) as exc:
            unknown = method != "GET" and phase != "connect"
            message = f"{route} {phase} failed. {exc or 'Interrupted'}"
            if unknown:
                message += " Outcome unknown. Inspect the target before retrying."
            code = 130 if isinstance(exc, KeyboardInterrupt) else 4
            raise Error(message, code, phase=phase, bytes=count, outcome_unknown=unknown) from exc
        finally:
            connection.close()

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
        query = {"drive": "cdrom"}
        if path:
            query["path"] = path
        if expected is not None:
            query["expected"] = expected or "empty"
        return self._request("guest/media", "POST" if expected is None else "PUT", query=query, deadline=deadline)

    def change_floppy(self, mount, expected, deadline):
        query = {"drive": "floppy", "expected": expected}
        if mount:
            query.update(path=mount.source.path, read_write=int(mount.read_write), fork=int(mount.fork))
        return self._request("guest/media", "PUT", query=query, deadline=deadline)

    def make_folder(self, path):
        return self._request("files/folder", "POST", query={"path": path})

    def delete(self, path):
        return self._request("files", "DELETE", query={"path": path})

    def listing(self, remote):
        return self._request("image" if remote.image else "files", query=_query(remote))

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
        route, query = "files/content" if replace else "files/create", _query(remote)
        if remote.image:
            route = "image/content"
            if replace:
                query["replace"] = 1
        with local.open("rb") as source:
            result = self._request(route, "PUT", query=query, source=source)
        return {**result, "path": remote.path}

    def download(self, remote, destination):
        route = "image/content" if remote.image else "files/content"
        return self._download(route, _query(remote), destination)

    def screenshot(self, destination):
        return self._download("screen.jpg", None, destination)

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
        query = {"action": action}
        if owner:
            query["owner"] = owner
        return self._request("input/session", "POST", query=query, deadline=deadline)

    def send_input(self, owner, kind, params, deadline):
        return self._request("input/" + kind, "POST", query={**params, "owner": owner}, deadline=deadline)

    def _download(self, route, query, destination):
        if not isinstance(destination, (str, Path)):
            count = self._request(route, query=query, sink=destination)
            return {"bytes": count, "path": "-"}
        path = Path(destination)
        if os.path.lexists(path):
            raise Error(f"{path} already exists.", 3)
        with tempfile.NamedTemporaryFile(dir=path.parent) as temp:
            count = self._request(route, query=query, sink=temp)
            temp.flush()
            try:
                os.link(temp.name, path)
            except FileExistsError:
                raise Error(f"{path} already exists.", 3) from None
        return {"bytes": count, "path": str(path)}


def _query(remote):
    if remote.image:
        return {"image": remote.image, "path": remote.path}
    return {"path": remote.path}
