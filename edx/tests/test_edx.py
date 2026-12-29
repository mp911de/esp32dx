import base64
import fcntl
import hashlib
import io
import http.server
import json
import os
import re
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import urllib.parse
import zlib
from pathlib import Path
from unittest.mock import ANY, Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from edxlib import api, cli, media, player, scan
from edxlib.service import Client, Error, Target


class Commands(unittest.TestCase):
    def invoke(self, *args):
        stream = io.TextIOWrapper(io.BytesIO())
        with patch("sys.stdout", stream), patch.dict(os.environ, EDX_TARGET="example"):
            code = cli.main(list(args))
            stream.flush()
            return code, stream.buffer.getvalue()

    def test_explicit_target_wins(self):
        with patch.object(Client, "status", autospec=True, return_value={"system": {}}) as status:
            code, data = self.invoke("status", "--json", "--target", "local:3000")
            self.assertEqual(code, 0)
            self.assertEqual(json.loads(data)["target"], "local:3000")
            self.assertEqual(status.call_args.args[0].target, Target("local", 3000))

    def test_invalid_targets(self):
        for target in ("", "host:0", "host:65536", "http://host", "host/a", "a,b"):
            with self.assertRaises(Error):
                Target.parse(target)

    def test_json_never_prompts_or_mixes_binary(self):
        with patch.object(Client, "_request") as request, patch("builtins.input") as prompt:
            for args in (["hdd", "create", "2"], ["cdrom", "delete", "demo.iso"],
                         ["cp", "c:/TEST", "-"], ["hdd", "download", "a.img", "-"],
                         ["storage", "download", "/foo", "-"], ["kvm", "screenshot", "-o", "-"]):
                code, data = self.invoke("--json", *args)
                self.assertEqual((code, json.loads(data)["error"]["kind"]), (2, "usage"))
            request.assert_not_called()
            prompt.assert_not_called()

    def test_binary_has_no_trailing_text(self):
        def read(route, *, receive, **options):
            sink = receive(Mock())
            return sink.write(b"\x00\xff\n")

        with patch.object(Client, "status", return_value={"system": {"attached": "a.img"}}), \
                patch.object(Client, "_request", side_effect=read):
            for args in (["cp", "C:/file", "-"], ["hdd", "file", "download", "a.img", "/foo", "-"],
                         ["cdrom", "download", "foo.iso", "-"], ["storage", "download", "Disk1.img", "-"],
                         ["kvm", "screenshot", "-o", "-"]):
                self.assertEqual(self.invoke(*args), (0, b"\x00\xff\n"))

    def test_implicit_dash_is_a_filename(self):
        client = Mock()
        for name in (None, "./-"):
            media.download(client, media.Remote.disc("-"), name)
            self.assertEqual(client.download.call_args.args[-1], Path("-"))

    def test_upload_destinations(self):
        with patch.object(Client, "upload", return_value={}) as upload:
            for args, remote in (
                (["hdd", "upload", "dir/work.img"], media.Remote.disk("work.img")),
                (["hdd", "file", "upload", "work.img", "dir/File.txt"], media.Remote.guest("work.img", "/File.txt")),
                (["cdrom", "upload", "dir/File.txt", "docs/"], media.Remote.disc("docs/File.txt")),
                (["storage", "upload", "dir/File.txt"], media.Remote("/File.txt")),
                (["storage", "upload", "dir/File.txt", "/setup/"], media.Remote("/setup/File.txt")),
                (["storage", "upload", "dir/File.txt", "setup/a.txt"], media.Remote("/setup/a.txt")),
            ):
                code, data = self.invoke("--json", *args)
                self.assertEqual(code, 0, data)
                self.assertEqual(upload.call_args.args[0], remote)

    def test_force_replaces_in_one_request(self):
        with tempfile.TemporaryDirectory() as root:
            local = Path(root) / "a.img"
            local.write_bytes(b"new")
            for args, route, confirm in (
                (["hdd", "upload"], "files/images/a.img", "size"),
                (["storage", "upload"], "files/a.img", "size"),
                (["cdrom", "upload"], "files/discs/a.img", "size"),
                (["hdd", "file", "upload", "work.img"], "files/images/work.img/a.img", "name"),
            ):
                for flags, headers in (([], {"If-None-Match": "*"}), (["--force"], {}), (["-f"], {})):
                    with patch.object(Client, "_request", return_value={"ok": True}) as request:
                        code, data = self.invoke("--json", *args, *flags, str(local))
                        self.assertEqual(code, 0, data)
                        request.assert_called_once_with(route, "PUT", headers=headers, source=ANY, confirm=confirm)

    def test_force_shows_a_refusal(self):
        with tempfile.NamedTemporaryFile(suffix=".img") as local, \
                patch.object(Client, "_request", side_effect=Error("A.IMG exists already.", 3, http_status=409)) as request:
            code, data = self.invoke("--json", "hdd", "file", "upload", "--force", "work.img", local.name, "/A.IMG")
            self.assertEqual((code, json.loads(data)["error"]["message"]), (3, "A.IMG exists already."))
            request.assert_called_once()

    def test_force_is_for_uploads_only(self):
        with patch.object(Client, "_request") as request:
            for args in (["hdd", "download", "--force", "a.img"], ["storage", "download", "-f", "a.img"],
                         ["hdd", "create", "--force", "2"], ["cp", "-f", "D:/a", "b"], ["cp", "-f", __file__, "C:/"]):
                self.assertIn(self.invoke("--json", *args)[0], (2, 3), args)
            request.assert_not_called()

    def test_sd_paths(self):
        with patch.object(Client, "_request", return_value={}) as request:
            for args, path in (([], "/"), (["/"], "/"), (["setup/"], "/setup"), (["/setup"], "/setup")):
                self.assertEqual(self.invoke("storage", "list", *args, "--json")[0], 0)
                request.assert_called_with("files" + path, check=ANY)
            request.reset_mock()
            for path in ("/images/.active", "/.hidden/file", "a/.x", "/discs/.inserted", "a/../b", "//a",
                         "C:/file", "/EdxWork/test.img", "ESP386.TMP", "ESP386.bak", "a//b", "a\\b"):
                for group, verb in (("storage", "list"), ("floppy", "mount")):
                    self.assertEqual(self.invoke(group, verb, path, "--json")[0], 2, path)
            request.assert_not_called()

    def test_floppy_flags_and_receipt(self):
        for flags in ([], ["--read-write"], ["--fork"], ["--fork", "--read-write"], ["--read-write", "--fork"]):
            fork, writable = "--fork" in flags, "--read-write" in flags
            final = floppy("b2", source="/setup", backing="/setup-fork" if fork else "/setup",
                           fork=fork, read_write=writable)
            with patch.object(Client, "status", side_effect=[floppy("a1"), floppy("b2", pending=True), final]), \
                    patch.object(Client, "_request", return_value={"ok": True, "revision": "b2"}) as request, \
                    patch("time.sleep"):
                code, data = self.invoke("--json", "floppy", "mount", "setup", *flags)
                self.assertEqual(code, 0, data)
                self.assertEqual(json.loads(data)["result"], {"floppy": final["system"]["floppy"]})
                request.assert_called_once_with("guest/drives/floppy", "PUT", deadline=ANY,
                                                headers={"If-Match": '"a1"'}, query={
                    "path": "/setup", "read_write": int(writable), "fork": int(fork)
                })

    def test_floppy_eject(self):
        with patch.object(Client, "_request", side_effect=[floppy("a1"), {"ok": True, "revision": "b2"},
                                                           floppy("b2")]) as request:
            code, data = self.invoke("floppy", "eject")
            self.assertEqual(code, 0)
            self.assertIn(b"empty", data)
            self.assertEqual(request.call_args_list[1].args, ("guest/drives/floppy", "DELETE"))
            self.assertEqual(request.call_args_list[1].kwargs["headers"], {"If-Match": '"a1"'})

    def test_status_distinguishes_external_media(self):
        with patch.object(Client, "status", return_value=floppy("a1", source=None, backing=None)):
            self.assertIn(b"external", self.invoke("status")[1])


def floppy(revision, **fields):
    return {"system": {"floppy": {"revision": revision, "pending": False, "outcome": "ok", "error": "",
                                   "source": "", "backing": "", "fork": False, "read_write": False, **fields}}}


class Floppy(unittest.TestCase):
    def test_no_change_when_unsupported_or_pending(self):
        for state in ({"system": {}}, floppy("a1", pending=True), floppy(None)):
            client = Mock()
            client.status.return_value = state
            with self.assertRaises(Error) as caught:
                media.change_floppy(client, None)
            self.assertEqual(caught.exception.code, 3)
            client.change_floppy.assert_not_called()

    def test_failed_or_superseded_change(self):
        for state, reason in ((floppy("b2", outcome="failed", error="Bad disk", source="/old.img",
                                      backing="/old.img"), "Bad disk"),
                              (floppy("c3"), "superseded")):
            client = Mock()
            client.status.side_effect = [floppy("a1"), state]
            client.change_floppy.return_value = {"ok": True, "revision": "b2"}
            with self.assertRaisesRegex(Error, reason) as caught:
                media.change_floppy(client, None)
            self.assertEqual(caught.exception.code, 3)
            self.assertEqual(caught.exception.details["floppy"], state["system"]["floppy"])
            client.change_floppy.assert_called_once()

    def test_fork_must_have_distinct_backing(self):
        client = Mock()
        client.change_floppy.return_value = {"ok": True, "revision": "b2"}
        client.status.side_effect = [floppy("a1"), floppy("b2", source="/setup", backing="/setup", fork=True)]
        with self.assertRaisesRegex(Error, "differs"):
            media.change_floppy(client, media.Mount(media.Remote.storage("setup"), fork=True))

    def test_unconfirmed_change_never_replays(self):
        for state in (Error("Deadline expired.", 5), Error("offline", 4), floppy("b2", source="/old", backing="/old")):
            client = Mock()
            client.status.side_effect = [floppy("a1"), state]
            client.change_floppy.return_value = {"ok": True, "revision": "b2"}
            with self.assertRaises(Error) as caught:
                media.change_floppy(client, None)
            self.assertTrue(caught.exception.details["outcome_unknown"])
            client.change_floppy.assert_called_once()


class Service(unittest.TestCase):
    def test_conditional_and_explicit_disc_changes(self):
        client = Client(Target("example"))
        with patch.object(client, "_request") as request:
            client.change_disc("/discs/demo", "", 10)
            request.assert_called_with("guest/drives/cdrom", "PUT", deadline=10,
                                       headers={"If-Match": '"empty"'}, query={"path": "/discs/demo"})
            client.change_disc("", "/discs/demo", 10)
            request.assert_called_with("guest/drives/cdrom", "DELETE", deadline=10,
                                       headers={"If-Match": '"/discs/demo"'}, query=None)
            client.change_disc("", None, 10)
            request.assert_called_with("guest/drives/cdrom", "DELETE", deadline=10, headers=None, query=None)

    def test_folder_lookup_propagates_service_failures(self):
        client = Client(Target("example"))
        folder = media.Remote.disc("demo")
        with patch.object(client, "listing", side_effect=[Error("missing", 3, http_status=404), Error("offline", 4)]):
            self.assertFalse(client.folder_exists(folder))
            with self.assertRaisesRegex(Error, "offline"):
                client.folder_exists(folder)

    def test_probe_only_retries_out_of_frame_spots(self):
        client = Client(Target("example"))
        errors = [Error("A spot lies outside the picture", 3, http_status=400),
                  Error("Invalid spot", 3, http_status=400)]
        with patch.object(client, "_request", side_effect=errors):
            self.assertIn("error", client.probe([[5, 455, 1, 1]], 10))
            with self.assertRaisesRegex(Error, "Invalid spot"):
                client.probe([], 10)


def busy(after=2):
    return Error("busy", 3, http_status=429, retry_after=after)


class Busy(unittest.TestCase):
    def setUp(self):
        self.now = 0.0
        self.sleeps = []
        self.notes = []
        self.client = Client(Target("example"), notice=self.notes.append)

    def sleep(self, seconds):
        self.sleeps.append(seconds)
        self.now += seconds

    def request(self, replies, *args, **options):
        with patch.object(self.client, "_send", side_effect=replies) as send, \
                patch("edxlib.service.time", Mock(monotonic=lambda: self.now, sleep=self.sleep)):
            try:
                return self.client._request(*args, **options), send.call_count
            except Error as exc:
                return exc, send.call_count

    def test_waits_for_retry_after_and_repeats(self):
        source = io.BytesIO(b"abc")
        source.read()
        result, count = self.request([busy(), busy(3), {"ok": True}], "files/a", "PUT", source=source)
        self.assertEqual((result, count, self.sleeps, source.tell()), ({"ok": True}, 3, [2, 3], 0))
        self.assertEqual(self.notes, ["The Device is busy. Waiting up to 10 seconds."])

    def test_gives_up_after_ten_seconds(self):
        for after in (1, 2, 4, 60):
            self.setUp()
            result, count = self.request(lambda *a, **k: self.fail_busy(after), "files/a", "PUT")
            self.assertEqual((result.code, sum(self.sleeps), len(self.notes)), (3, 10, 1), after)
            self.assertEqual(str(result), "The Device is busy with other transfers. Nothing was changed.")

    def fail_busy(self, after):
        raise busy(after)

    def test_other_errors_fail_at_once(self):
        for status in (404, 408, 409, 422, 423, 503, 507, None):
            error = Error("refused", 4, http_status=status)
            result, count = self.request([error], "files/a")
            self.assertEqual((result, count, self.sleeps, self.notes), (error, 1, [], []), status)

    def test_keeps_the_deadline(self):
        result, count = self.request(lambda *a, **k: self.fail_busy(4), "status", deadline=6)
        self.assertEqual((result.code, self.now), (5, 6))


class Parts(unittest.TestCase):
    PART = 256 << 10

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.local = Path(folder.name) / "disk.img"
        self.data = os.urandom(3 * self.PART + 5)
        self.local.write_bytes(self.data)
        self.stored = {}
        self.calls = []
        self.fail = {}

    def device(self, route, method="GET", *, query=None, headers=None, part=None, **options):
        if route == "status":
            return {"upload_part": self.PART}
        self.assertEqual(headers["If-None-Match"], "*")
        first, last, total = re.fullmatch(r"bytes (?:(\d+)-(\d+)|\*)/(\d+)", headers["Content-Range"]).groups()
        offset, total = int(first or 0), int(total)
        self.assertEqual(len(part), int(last) - offset + 1 if last else 0)
        self.calls.append((query["id"], offset, len(part)))
        kept = self.stored.setdefault(query["id"], bytearray())
        if not part:
            return {"offset": len(kept)}
        if offset in self.fail:
            raise self.fail[offset]
        self.assertEqual((offset, int(query["crc"], 16)), (len(kept), zlib.crc32(part)))
        kept += part
        return {"ok": True, "offset": len(kept), "size": total, "complete": len(kept) == total,
                "name": "DISK.IMG" if ".img/" in route else ""}

    def upload(self, remote=None):
        client = Client(Target("example"))
        with patch.object(client, "_request", side_effect=self.device):
            return client.upload(remote or media.Remote("/disk.img"), self.local)

    def test_continues_where_the_last_run_stopped(self):
        self.fail = {2 * self.PART: Error("dropped.", 4, phase="upload")}
        with self.assertRaisesRegex(Error, "dropped. 524,288 of 786,437 bytes are stored for 10 minutes. "
                                           "The same command continues.") as caught:
            self.upload()
        self.assertEqual((caught.exception.code, caught.exception.details["stored"]), (4, 2 * self.PART))
        self.fail, self.calls = {}, []
        self.assertEqual(self.upload(), {"ok": True, "size": len(self.data), "path": "/disk.img"})
        self.assertEqual([call[1:] for call in self.calls], [(0, 0), (2 * self.PART, self.PART), (3 * self.PART, 5)])
        self.assertEqual(bytes(next(iter(self.stored.values()))), self.data)

    def test_busy_message_names_the_stored_part(self):
        self.fail = {self.PART: busy()}
        with self.assertRaisesRegex(Error, "^The Device is busy with other transfers. 262,144 of .* continues.$") as caught:
            self.upload()
        self.assertEqual(caught.exception.code, 3)

    def test_a_refusal_promises_nothing(self):
        for status in (409, 423, 507):
            self.fail = {self.PART: Error("refused", 3, http_status=status)}
            self.stored = {}
            with self.assertRaisesRegex(Error, "^refused$"):
                self.upload()

    def test_a_changed_file_starts_over(self):
        self.fail = {self.PART: Error("dropped.", 4)}
        with self.assertRaises(Error):
            self.upload()
        self.fail, self.calls = {}, []
        os.utime(self.local, (1, 1))
        self.upload()
        self.assertEqual(self.calls[1][1], self.PART)
        self.data = b"x" + self.data[1:]
        self.local.write_bytes(self.data)
        self.calls = []
        self.upload()
        self.assertEqual(self.calls[1][1], 0)
        self.assertEqual(len(self.stored), 2)

    def test_the_target_belongs_to_the_id(self):
        for remote in (media.Remote("/a"), media.Remote("/b"), media.Remote("/a", "/images/w.img")):
            self.upload(remote)
        self.assertEqual(len(self.stored), 3)

    def test_a_change_during_the_upload_sends_no_mixed_file(self):
        send = self.device

        def changing(route, *args, headers=None, **options):
            result = send(route, *args, headers=headers, **options)
            if headers and headers["Content-Range"].startswith(f"bytes {self.PART}-"):
                self.local.write_bytes(b"y" * len(self.data))
            return result

        with patch.object(self, "device", changing), self.assertRaisesRegex(Error, "local file changed") as caught:
            self.upload()
        self.assertEqual(caught.exception.code, 3)
        self.assertEqual(bytes(next(iter(self.stored.values()))), self.data[:2 * self.PART])

    def test_small_files_and_older_firmware_use_one_request(self):
        for data, status in ((b"small", None), (self.data, {"system": {}})):
            self.local.write_bytes(data)
            client = Client(Target("example"))
            with patch.object(client, "_request", side_effect=[status, {"ok": True}] if status else [{"ok": True}]) as request:
                client.upload(media.Remote("/disk.img"), self.local)
                request.assert_called_with("files/disk.img", "PUT", headers={"If-None-Match": "*"}, source=ANY,
                                           confirm="size")


class Device(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def reply(self, status, body, **headers):
        body = body if isinstance(body, bytes) else json.dumps(body).encode()
        self.send_response(status)
        for name, value in headers.items():
            self.send_header(name.replace("_", "-"), value)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        drop, self.server.drop = self.server.drop, None
        self.wfile.write(body[:drop])
        self.close_connection = drop is not None

    def parse_request(self):
        parsed = super().parse_request()
        if parsed:
            self.server.seen.append((self.command, self.path, dict(self.headers), self.client_address))
        return parsed

    def do_GET(self):
        path = urllib.parse.unquote(self.path.removeprefix("/api/v1"))
        if path == "/status":
            return self.reply(200, {"upload_part": Parts.PART})
        if path == "/files/folder":
            return self.reply(200, {"path": "/folder", "entries": []})
        data = self.server.files.get(path)
        if data is None:
            return self.reply(404, b"No file has this path.")
        tag = f'"{len(data):x}-{zlib.crc32(data):x}"'
        if self.server.weak is not None:
            return self.reply(200, data, Content_Disposition="attachment", **self.server.weak)
        headers = {"ETag": tag, "Accept_Ranges": "bytes"}
        asked = re.fullmatch(r"bytes=(\d+)-", self.headers.get("Range", ""))
        if not asked or self.headers.get("If-Range", tag) != tag:
            return self.reply(200, data, **headers)
        first = int(asked[1])
        if first >= len(data):
            return self.reply(416, b"The range starts behind the end.", Content_Range=f"bytes */{len(data)}")
        return self.reply(206, data[first:], Content_Range=f"bytes {first}-{len(data) - 1}/{len(data)}", **headers)

    def do_PUT(self):
        url = urllib.parse.urlsplit(self.path)
        path = urllib.parse.unquote(url.path.removeprefix("/api/v1"))
        query = dict(urllib.parse.parse_qsl(url.query))
        body = self.rfile.read(int(self.headers["Content-Length"]))
        if self.headers.get("If-None-Match") == "*" and path in self.server.files:
            return self.reply(412, b"This path exists already.")
        whole = f"bytes 0-{len(body) - 1}/{len(body)}"
        first, total = re.fullmatch(r"bytes (?:(\d+)-\d+|\*)/(\d+)", self.headers.get("Content-Range", whole)).groups()
        kept = self.server.parts.setdefault(query.get("id"), bytearray())
        if first is not None:
            if int(first) == self.server.refuse:
                self.close_connection = True
                return None
            if int(first) != len(kept) or "crc" in query and int(query["crc"], 16) != zlib.crc32(body):
                return self.reply(409, {"ok": False, "offset": len(kept)})
            kept += body
        complete = len(kept) == int(total)
        if complete:
            self.server.files[path] = bytes(kept)
        return self.reply(201 if complete else 200,
                          {"ok": True, "offset": len(kept), "size": int(total), "complete": complete, "name": ""})


class Wire(unittest.TestCase):
    PATH = "/files/setup/Grün %2F & 1.img"

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.copy = self.folder / "copy"
        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Device)
        self.server.files, self.server.parts, self.server.seen = {}, {}, []
        self.server.drop = self.server.refuse = self.server.weak = None
        self.server.handle_error = lambda *args: None
        threading.Thread(target=self.server.serve_forever, args=(0.01,), daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        self.client = Client(Target("127.0.0.1", self.server.server_port))
        self.remote = media.Remote(self.PATH.removeprefix("/files"))
        self.data = os.urandom(300001)

    def interrupt(self, size=100000):
        self.server.files[self.PATH] = self.data
        self.server.drop = size
        with self.assertRaisesRegex(Error, f"{size:,} of 300,001 bytes are kept in .* The same command continues.") as caught:
            self.client.download(self.remote, self.copy)
        self.assertEqual((caught.exception.code, caught.exception.details["stored"]), (4, size))
        self.assertFalse(self.copy.exists())
        self.assertEqual(len(list(self.folder.iterdir())), 2)

    def finish(self, data):
        self.assertEqual(self.client.download(self.remote, self.copy), {"bytes": len(data), "path": str(self.copy)})
        self.assertEqual(self.copy.read_bytes(), data)
        self.assertEqual(list(self.folder.iterdir()), [self.copy])

    def test_download_continues(self):
        self.interrupt()
        self.server.drop = 50000
        with self.assertRaisesRegex(Error, "150,000 of 300,001"):
            self.client.download(self.remote, self.copy)
        self.server.seen.clear()
        self.finish(self.data)
        (_, path, headers, _), = self.server.seen
        self.assertEqual(path, "/api/v1/files/setup/Gr%C3%BCn%20%252F%20%26%201.img")
        self.assertEqual(headers["Range"], "bytes=150000-")
        self.assertRegex(headers["If-Range"], '^"[0-9a-f]+-[0-9a-f]+"$')

    def test_download_starts_over_when_the_file_changed(self):
        self.interrupt()
        self.data = self.server.files[self.PATH] = os.urandom(300001)
        self.finish(self.data)

    def test_download_starts_over_behind_the_end(self):
        self.interrupt()
        partial, = self.folder.glob(".edx-*.part")
        partial.write_bytes(self.data)
        self.finish(self.data)

    def test_download_drops_the_part_of_a_deleted_file(self):
        self.interrupt()
        self.server.files.clear()
        with self.assertRaisesRegex(Error, "No file has this path.$"):
            self.client.download(self.remote, self.copy)
        self.assertEqual(list(self.folder.iterdir()), [])

    def test_download_keeps_nothing_without_a_strong_etag(self):
        self.server.files[self.PATH] = self.data
        for weak in ({"ETag": 'W/"493e1-1"'}, {}):
            with self.subTest(weak):
                self.server.weak = weak
                self.server.drop = 100000
                with self.assertRaises(Error) as caught:
                    self.client.download(self.remote, self.copy)
                self.assertEqual(caught.exception.code, 4)
                self.assertNotIn("The same command continues", str(caught.exception))
                self.assertNotIn("stored", caught.exception.details)
                self.assertEqual(list(self.folder.iterdir()), [])
                self.server.seen.clear()
                self.finish(self.data)
                self.assertNotIn("Range", self.server.seen[0][2])
                self.copy.unlink()

    def test_one_download_per_destination(self):
        self.interrupt()
        partial, = self.folder.glob(".edx-*.part")
        with partial.open("rb") as other:
            fcntl.flock(other, fcntl.LOCK_EX)
            with self.assertRaisesRegex(Error, "is running"):
                self.client.download(self.remote, self.copy)
        self.finish(self.data)

    def test_a_folder_is_no_file_and_a_file_no_folder(self):
        self.server.files["/files/demo.iso"] = self.data
        self.assertFalse(self.client.folder_exists(media.Remote("/demo.iso")))
        self.assertTrue(self.client.folder_exists(media.Remote("/folder")))
        with self.assertRaisesRegex(Error, "No file has this path."):
            self.client.download(media.Remote("/folder"), self.copy)
        self.assertEqual(list(self.folder.iterdir()), [])

    def test_upload_continues(self):
        self.data *= 2
        local = self.folder / "local"
        local.write_bytes(self.data)
        self.server.refuse = Parts.PART
        with self.assertRaisesRegex(Error, "262,144 of 600,002 bytes are stored"):
            self.client.upload(self.remote, local)
        self.server.refuse = None
        self.server.seen.clear()
        self.client.upload(self.remote, local)
        self.assertEqual(self.server.files[self.PATH], self.data)
        puts = [entry for entry in self.server.seen if entry[0] == "PUT"]
        self.assertEqual([headers["Content-Range"] for _, _, headers, _ in puts],
                         ["bytes */600002", "bytes 262144-524287/600002", "bytes 524288-600001/600002"])
        self.assertEqual(len({address for *_, address in puts}), 1)

    def test_upload_never_replaces_without_force(self):
        local = self.folder / "local"
        for data in (b"small", self.data):
            local.write_bytes(data)
            self.server.files[self.PATH] = b"old"
            with self.assertRaisesRegex(Error, "exists already") as caught:
                self.client.upload(self.remote, local)
            self.assertEqual((caught.exception.code, caught.exception.details["http_status"]), (3, 412))
            self.assertEqual(self.server.files[self.PATH], b"old")
            self.server.parts.clear()
            self.client.upload(self.remote, local, True)
            self.assertEqual(self.server.files[self.PATH], data)
            self.server.parts.clear()


class Scan(unittest.TestCase):
    JOINED = ("> status\nVersion: 0.1.0 (p4pc+radio-s3)\n\x1b[0;32mI (1) wifi: noise\x1b[0m\n"
              "ESP32-P4 rev v1.3, 2 HP cores @ 360 MHz, 1 LP core @ 16.6 MHz\nEthernet: Ready (Link down)\n"
              "Display: Touch Display 2 5 inch 720x1280, 3600 KB\n> radio\nSSID:    home\n"
              "Address: 192.168.2.163\nBluetooth: No radio\n")

    def table(self, ports, texts, heard=()):
        stream = io.StringIO()
        with patch.object(scan, "usb_ports", return_value=ports), patch.object(scan, "browse", return_value=dict(heard)), \
                patch.object(scan, "console", side_effect=lambda port: texts[port]), patch("sys.stdout", stream), \
                patch.dict(os.environ, clear=True):
            self.assertEqual(cli.main(["scan"]), 0)
        return [re.split(" {2,}", line) for line in stream.getvalue().splitlines() if line.strip("- ")]

    def test_one_entry_per_board_in_two_lines(self):
        ports = {"E8:F6:0A:E2:E6:0A": "/dev/cu.usbmodem2101", "E8:F6:0A:E2:E6:0F": "/dev/cu.usbmodem1101"}
        texts = {"/dev/cu.usbmodem1101": self.JOINED, "/dev/cu.usbmodem2101": ""}
        self.assertEqual(self.table(ports, texts), [
            ["IP", "Display", "Radio"],
            ["Chip", "Serial", "Port"],
            ["192.168.2.163", "Touch Display 2 5 inch 720x1280, 3600 KB", "S3"],
            ["ESP32-P4 v1.3", "E8:F6:0A:E2:E6:0F", "/dev/cu.usbmodem1101"],
            ["", "E8:F6:0A:E2:E6:0A", "/dev/cu.usbmodem2101"]])
        self.assertNotIn("home", str(self.table(ports, texts)))

    def test_console_and_announcement_merge_by_serial(self):
        ports = {"E8:F6:0A:E2:E6:0F": "/dev/cu.usbmodem1101"}
        other = {**HEARD, "serial": "AA:BB:CC:DD:EE:FF", "ip": "192.168.2.9", "radio": "POE-ISO"}
        heard = {HEARD["serial"]: HEARD, other["serial"]: other}
        self.assertEqual(self.table(ports, {"/dev/cu.usbmodem1101": ""}, heard)[2:], [
            ["192.168.2.163", "Touch Display 2 5 inch 720x1280, 3600 KB", "S3"],
            ["ESP32-P4 v1.3", "E8:F6:0A:E2:E6:0F", "/dev/cu.usbmodem1101"],
            ["192.168.2.9", "Touch Display 2 5 inch 720x1280, 3600 KB", "POE-ISO"],
            ["ESP32-P4 v1.3", "AA:BB:CC:DD:EE:FF"]])

    def test_what_the_console_does_not_say_stays_empty(self):
        empty = {"ip": "", "display": "", "radio": "", "chip": ""}
        for text in ("", "\x00\xff garbage\nrst:0x17\n", "esp386dx> "):
            self.assertEqual(scan.describe(text), empty)
        setup = scan.describe("Version: 0.1.0 (p4pc+radio)\nEthernet: Ready (Link up), 10.0.0.7\nWi-Fi: Setup\n")
        self.assertEqual(setup, {**empty, "ip": "10.0.0.7", "radio": "POE-ISO"})
        self.assertEqual(scan.describe("Version: 0.1.0 (p4pc)\n")["radio"], "No")
        self.assertEqual(scan.describe("Version: 0.1.0 (p4pc+radio)\nWi-Fi: No radio\n")["radio"], "No")

    def test_a_port_that_does_not_open_or_is_held_gives_no_text(self):
        self.assertEqual(scan.console("/dev/cu.no-such-board"), "")
        with tempfile.NamedTemporaryFile() as held:
            fcntl.flock(held, fcntl.LOCK_EX)
            self.assertEqual(scan.console(held.name), "")


def name(text):
    return b"".join(bytes([len(label)]) + label.encode() for label in text.split(".")) + b"\0"


def reply(serial="E8:F6:0A:E2:E6:0F", address="192.168.2.163", radio="ESP32-S3", query_id=0):
    service = name("_esp386dx._tcp.local")
    packet = struct.pack(">6H", query_id, 0x8400, 1, 1, 0, 3) + service + struct.pack(">HH", 12, 1)
    instance = b"\x0fesp386dx-e2e60f\xc0\x0c"
    packet += b"\xc0\x0c" + struct.pack(">HHIH", 12, 1, 10, len(instance))
    at = len(packet)
    packet += instance
    host = b"\x0fesp386dx-e2e60f\xc0\x1b"
    packet += struct.pack(">H", 0xC000 | at) + struct.pack(">HHIH", 33, 0x8001, 10, 6 + len(host)) + b"\0\0\0\0\0\x50"
    target = len(packet)
    packet += host
    text = b"".join(bytes([len(item)]) + item for item in (
        b"txtvers=1", b"serial=" + serial.encode(), b"chip=ESP32-P4", b"rev=v1.3", b"radio=" + radio.encode(),
        b"display=Display: Touch Display 2 5 inch 720x1280, 3600 KB"))
    packet += struct.pack(">H", 0xC000 | at) + struct.pack(">HHIH", 16, 0x8001, 10, len(text)) + text
    packet += struct.pack(">H", 0xC000 | target) + struct.pack(">HHIH", 1, 0x8001, 10, 4) + socket.inet_aton(address)
    return packet


HEARD = {"ip": "192.168.2.163", "display": "Touch Display 2 5 inch 720x1280, 3600 KB", "radio": "S3",
         "chip": "ESP32-P4 v1.3", "serial": "E8:F6:0A:E2:E6:0F", "port": ""}


class Announced(unittest.TestCase):
    def responder(self, multicast):
        heard = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.addCleanup(heard.close)
        heard.bind(("" if multicast else "127.0.0.1", 0))
        if multicast:
            try:
                heard.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP,
                                 socket.inet_aton("224.0.0.251") + socket.inet_aton("0.0.0.0"))
            except OSError as exc:
                self.skipTest(f"No multicast interface. {exc}")
        heard.settimeout(2)
        seen = []

        def answer():
            try:
                query, source = heard.recvfrom(9000)
            except OSError:
                return
            seen.append(query)
            heard.sendto(b"\xff\x00 garbage", source)
            heard.sendto(reply(query_id=struct.unpack_from(">H", query)[0]), source)

        thread = threading.Thread(target=answer, daemon=True)
        thread.start()
        self.addCleanup(thread.join)
        return heard.getsockname()[1], seen

    def browse(self, group):
        with patch.object(scan, "BROWSE_SECONDS", 0.5):
            return scan.browse(group, 0)

    def test_wire_format(self):
        self.assertEqual(list(scan.announced(reply(), "10.0.0.1")), [HEARD])
        self.assertEqual(scan.name_at(reply(), 12), ("_esp386dx._tcp.local", 34))
        self.assertEqual(next(scan.announced(reply(radio="X\x1b[2J\x07"), "10.0.0.1"))["radio"], "X[2J")
        self.assertEqual(list(scan.announced(struct.pack(">6H", 0, 0, 1, 0, 0, 0), "10.0.0.1")), [])
        with self.assertRaises(ValueError):
            scan.name_at(b"\0" * 12 + b"\xc0\x0c", 12)

    def test_query_is_a_one_shot_question_for_the_service(self):
        port, seen = self.responder(False)
        self.assertEqual(self.browse(("127.0.0.1", port)), {HEARD["serial"]: HEARD})
        self.assertEqual(seen, [struct.pack(">6H", 0, 0, 1, 0, 0, 0) + name("_esp386dx._tcp.local") + b"\0\x0c\0\x01"])

    def test_reply_to_a_multicast_question(self):
        port, seen = self.responder(True)
        self.assertEqual(self.browse(("224.0.0.251", port)), {HEARD["serial"]: HEARD})

    def test_nobody_answers(self):
        self.assertEqual(self.browse(("127.0.0.1", 9)), {})


class Transfer(unittest.TestCase):
    @unittest.skipUnless(Path("/sbin/newfs_msdos").is_file(), "Requires macOS FAT formatter")
    def test_partition_matches_volume(self):
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / "disk.img"
            media.format_fat(path, 4)
            with path.open("rb") as source:
                mbr = source.read(512)
                self.assertEqual(mbr[510:], b"\x55\xaa")
                start = int.from_bytes(mbr[454:458], "little")
                length = int.from_bytes(mbr[458:462], "little")
                self.assertLessEqual((start + length) * 512, path.stat().st_size)
                source.seek(start * 512)
                boot = source.read(512)
                self.assertEqual(int.from_bytes(boot[19:21], "little"), length)
                self.assertEqual(int.from_bytes(boot[28:32], "little"), start)
                self.assertEqual(boot[54:62], b"FAT16   ")

    def test_publication_conflict_or_interruption(self):
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / "copy"
            client = Client(Target("example"))

            reply = Mock(status=200, length=7, getheader=lambda name: '"7-1"' if name == "ETag" else None)

            def interrupted(route, receive, **options):
                receive(reply).write(b"partial")
                raise KeyboardInterrupt

            with patch.object(client, "_request", side_effect=interrupted), self.assertRaises(KeyboardInterrupt):
                client.download(media.Remote.disc("source"), path)
            self.assertFalse(path.exists())

            def concurrent(route, receive, **options):
                path.write_bytes(b"winner")
                return receive(reply).write(b"loser")

            with patch.object(client, "_request", side_effect=concurrent), self.assertRaises(Error) as caught:
                client.download(media.Remote.disc("source"), path)
            self.assertEqual(caught.exception.code, 3)
            self.assertEqual(path.read_bytes(), b"winner")
            self.assertEqual(list(path.parent.iterdir()), [path])

    def test_lost_reply_never_retries(self):
        with patch("http.client.HTTPConnection") as connection:
            http = connection.return_value
            http.getresponse.side_effect = ConnectionResetError
            with self.assertRaises(Error) as caught:
                Client(Target("example")).select("work.img")
            self.assertTrue(caught.exception.details["outcome_unknown"])
            http.request.assert_called_once_with("POST", "/api/v1/images/active?name=work.img", None, {})

    def test_path_boundaries(self):
        for name in ("../images", "/a", "a//b", "a/..", "a/.", ".INSERTED", "a\\b", "b:", "a."):
            with self.assertRaises(Error):
                media.Remote.disc(name)
        for name in ("", "/foo.img", "a/b.img", ".img", "x.iso"):
            with self.assertRaises(Error):
                media.Remote.disk(name)

    def test_c_uses_only_attached(self):
        client = Mock()
        for letter in "Cc":
            ref = media.drive(letter + ":/Foo.Txt")
            for system in ({}, {"attached": ""}):
                client.status.return_value = {"system": system, "selected": "other.img"}
                with self.assertRaises(Error):
                    media.resolve(client, ref)
            client.status.return_value = {"system": {"attached": "work.img"}}
            self.assertEqual(media.resolve(client, ref), media.Remote.guest("work.img", "/Foo.Txt"))

    def test_c_destination_is_read_only(self):
        client = Mock()
        with self.assertRaisesRegex(Error, "C:/ is read-only"):
            media.copy(client, __file__, "C:/", False)
        client.upload.assert_not_called()

    def test_mount_timeout_keeps_last_observation(self):
        client = Mock()
        client.status.side_effect = [{"system": {"cdrom": "/discs/old"}}, Error("Deadline expired.", 5)]
        with patch("time.sleep"), self.assertRaises(Error) as caught:
            media.mount(client, "/discs/new")
        self.assertEqual(caught.exception.details["observed"], "/discs/old")
        self.assertEqual(caught.exception.details["expected"], "/discs/new")

    def test_exchange_keeps_competing_disc(self):
        client = Mock()
        client.status.return_value = {"system": {"cdrom": ""}}
        client.change_disc.side_effect = Error("The disc changed.", 3, http_status=412)
        with self.assertRaises(Error) as caught:
            media.copy(client, __file__, "d:/", False)
        self.assertEqual(caught.exception.details["copied"], 1)
        self.assertEqual(client.change_disc.call_args.args[:2], ("/discs/exchange", ""))

    def test_exchange_copy_passes_force(self):
        with tempfile.TemporaryDirectory() as root:
            (Path(root) / "a").touch()
            for source, recursive in ((__file__, False), (root, True)):
                for force in (False, True):
                    client = Mock()
                    with patch.object(media, "inserted", return_value=""), patch.object(media, "mount"):
                        media.copy(client, source, "D:/", recursive, force)
                    client.upload.assert_called_once_with(ANY, ANY, force)

    def test_iso_is_never_ejected(self):
        client = Mock()
        client.status.return_value = {"system": {"cdrom": "/discs/demo.iso"}}
        client.folder_exists.return_value = False
        with self.assertRaises(Error):
            media.copy(client, __file__, "d:/", False)
        client.folder_exists.assert_called_once_with(media.Remote.disc("demo.iso"))
        client.change_disc.assert_not_called()

    def test_recursive_failure_preserves_cause_and_count(self):
        client = Mock()
        with tempfile.TemporaryDirectory() as root:
            for name in ("a", "b"):
                (Path(root) / name).touch()
            for mounted in ("", "/discs/old"):
                with patch.object(media, "inserted", return_value=mounted), \
                        patch.object(media, "mount") as mount, \
                        patch.object(client, "upload", side_effect=[{}, Error("exists", 3)]), \
                        self.assertRaises(Error) as caught:
                    media.copy(client, root, "D:/folder", True)
                exc = caught.exception
                self.assertEqual((exc.code, exc.details["copied"], exc.details["failed"]), (3, 1, "folder/b"))
                if mounted:
                    self.assertEqual([call.args[1] for call in mount.call_args_list], ["", mounted])
                    self.assertEqual([call.kwargs["expected"] for call in mount.call_args_list], [mounted, ""])
                else:
                    mount.assert_not_called()


def text_frame(message):
    payload = json.dumps(message).encode()
    return bytes([0x81, len(payload)]) + payload


class InputDevice(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path == "/api/v1/input":
            self.close_connection = True
            return self.input()
        text = self.path.endswith("screen.txt")
        if text:
            self.server.log.append("text")
        body = b"" if text else json.dumps({"ready": True}).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def input(self):
        server = self.server
        if server.refuse:
            return self.send_error(server.refuse)
        key = self.headers["Sec-WebSocket-Key"] + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
        accept = base64.b64encode(hashlib.sha1(key.encode()).digest())
        head = b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nSec-WebSocket-Accept: " + accept + b"\r\n\r\n"
        if server.owner:
            self.wfile.write(head + text_frame({"error": "Remote input is busy."}))
            return None
        server.owner = self.connection
        server.opened += 1
        try:
            self.wfile.write(head + text_frame({"ready": True}))
            while (frame := self.frame()) and frame[0] != 8:
                if frame[0] == 10:
                    server.pongs.append(frame[1])
                else:
                    self.answer(json.loads(frame[1]))
            if frame:
                self.wfile.write(b"\x88\x00")
        except OSError:
            pass
        finally:
            server.down.clear()
            server.buttons = 0
            server.owner = None
            server.log.append("released")

    def frame(self):
        head = self.rfile.read(2)
        if len(head) < 2:
            return None
        size = head[1] & 127
        if not head[1] & 128 or size == 127:
            raise AssertionError("Client frames are masked and small")
        if size == 126:
            size = int.from_bytes(self.rfile.read(2), "big")
        if size > 4096:
            raise AssertionError("Message too long")
        mask = self.rfile.read(4)
        return head[0] & 15, bytes(byte ^ mask[index % 4] for index, byte in enumerate(self.rfile.read(size)))

    def answer(self, message):
        server = self.server
        server.messages.append(message)
        if server.silent:
            return
        if server.drop:
            self.connection.shutdown(socket.SHUT_RDWR)
            return
        if server.error:
            self.wfile.write(text_frame({"id": message["id"], "error": server.error}))
            return
        for step in message["do"]:
            server.down |= set(step.get("down", ()))
            server.down -= set(step.get("up", ())) | set(step.get("press", ()))
            if "button" in step:
                change = step.get("state")
                server.buttons = (server.buttons | step["button"] if change == "down"
                                  else server.buttons & ~step["button"])
        server.log.append(f"down {sorted(server.down)}")
        reply = text_frame({"id": message["id"], "done": True})
        if server.fragments:
            payload = reply[2:]
            reply = (bytes([0x01, 5]) + payload[:5] + b"\x89\x02hi" + bytes([0x00, 3]) + payload[5:8]
                     + bytes([0x80, 126]) + (len(payload) - 8).to_bytes(2, "big") + payload[8:])
            for byte in reply:
                self.wfile.write(bytes([byte]))
                time.sleep(0.001)
        else:
            self.wfile.write(reply)


class InputTest(unittest.TestCase):
    def setUp(self):
        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), InputDevice)
        self.server.daemon_threads = True
        self.server.owner = self.server.error = self.server.refuse = None
        self.server.silent = self.server.drop = self.server.fragments = False
        self.server.log, self.server.messages, self.server.pongs = [], [], []
        self.server.down, self.server.buttons, self.server.opened = set(), 0, 0
        threading.Thread(target=self.server.serve_forever, args=(0.01,), daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        self.client = Client(Target("127.0.0.1", self.server.server_port))
        self.pc = api.Device(self.client)
        self.addCleanup(lambda: self.pc.player.connection and self.pc.player.release())

    def steps(self):
        return [step for message in self.server.messages for step in message["do"]]

    def lose(self):
        self.server.owner.shutdown(socket.SHUT_RDWR)
        self.eventually(lambda: self.server.owner is None)

    def eventually(self, condition):
        end = time.monotonic() + 2
        while not condition():
            self.assertLess(time.monotonic(), end)
            time.sleep(0.005)

    def assert_free(self):
        self.assertIsNone(self.pc.player.connection)
        self.assertEqual((self.server.owner, self.server.down, self.server.buttons), (None, set(), 0))


class Wired(InputTest):
    def test_old_actions_become_steps(self):
        for call, steps in (
            (lambda: self.pc.keys("29,46,-46,-29"), [{"down": [29]}, {"down": [46]}, {"up": [46]}, {"up": [29]}]),
            (lambda: self.pc.type("A", "us"), [{"down": [42]}, {"down": [30]}, {"up": [30]}, {"up": [42]}]),
            (lambda: self.pc.mouse(5, -3, 1, 1), [{"move": [5, -3]}, {"wheel": 1}, {"button": 6, "state": "up"},
                                                 {"button": 1, "state": "down"}]),
            (lambda: self.pc.mouse(buttons=7), [{"button": 7, "state": "down"}]),
            (lambda: self.pc.mouse(), [{"button": 7, "state": "up"}]),
        ):
            self.server.messages.clear()
            call()
            self.assertEqual(self.steps(), steps)
            self.assert_free()

    def test_new_actions_become_steps(self):
        for call, steps in (
            (lambda: self.pc.press([29, 46], 50, 3, 100), [{"press": [29, 46], "hold": 50, "repeat": 3, "interval": 100}]),
            (lambda: self.pc.click(repeat=2, interval=120), [{"button": 1, "hold": 0, "repeat": 2, "interval": 120}]),
            (lambda: self.pc.move(-40, 7, over=300), [{"move": [-40, 7], "over": 300}]),
            (lambda: self.pc.to(320, 200), [{"to": [320, 200], "over": 0}]),
            (lambda: self.pc.drag(2, move=[80, 0], over=300), [
                {"button": 2, "state": "down"}, {"move": [80, 0], "over": 300}, {"button": 2, "state": "up"}]),
            (lambda: self.pc.drag(to=[9, 8]), [
                {"button": 1, "state": "down"}, {"to": [9, 8], "over": 0}, {"button": 1, "state": "up"}]),
        ):
            self.server.messages.clear()
            call()
            self.assertEqual(self.steps(), steps)
            self.assertEqual(len(self.server.messages), 1)
            self.assert_free()

    def test_a_script_sends_all_its_input_over_one_connection(self):
        player.Player(self.client).play({"layout": "us", "steps": [
            {"do": [{"type": "a" * 40}, {"press": [28]}]}, {"do": [{"click": 1}]}]})
        self.assertEqual([len(message["do"]) for message in self.server.messages], [64, 16, 1, 1])
        self.assertEqual([message["id"] for message in self.server.messages], [1, 2, 3, 4])
        self.assertEqual((self.server.opened, self.server.log[-1]), (1, "released"))

    def test_fragmented_answers_and_pings(self):
        self.server.fragments = True
        self.pc.keys("106")
        self.pc.keys("-106")
        self.assertEqual(self.server.pongs, [b"hi", b"hi"])
        self.assertEqual(self.server.log, ["down [106]", "down []", "released"])

    def test_error_answers_release_and_refuse(self):
        self.pc.keys("106")
        self.server.error = "The Guest mouse takes relative movement only."
        with self.assertRaisesRegex(Error, "relative movement only") as caught:
            self.pc.drag(to=[1, 2])
        self.assertEqual((caught.exception.code, caught.exception.details["step"]), (3, 1))
        self.assert_free()

    def test_busy(self):
        self.pc.keys("106")
        with self.assertRaisesRegex(Error, "Remote input is busy.") as caught:
            api.Device(self.client).keys("30,-30")
        self.assertEqual(caught.exception.code, 3)
        self.assertEqual(self.server.down, {106})

    def test_missing_answer_ends_at_the_timeout(self):
        self.server.silent = True
        started = time.monotonic()
        with self.assertRaisesRegex(Error, "Deadline expired") as caught:
            self.pc.click(timeout=0.2)
        self.assertEqual(caught.exception.code, 5)
        self.assertLess(time.monotonic() - started, 1)
        self.assert_free()

    def test_lost_connection_fails_the_input_that_waits(self):
        self.server.drop = True
        with self.assertRaisesRegex(Error, "All keys and buttons were released") as caught:
            self.pc.keys("106")
        self.assertEqual(caught.exception.code, 4)
        self.eventually(lambda: self.server.owner is None)

    def test_lost_connection_fails_the_next_call(self):
        for call in (lambda: self.pc.keys("30"), lambda: self.pc.wait({"status": {"ready": True}})):
            self.pc.keys("106")
            self.lose()
            with self.assertRaisesRegex(Error, "All keys and buttons were released") as caught:
                call()
            self.assertEqual(caught.exception.code, 4)
            self.assert_free()
        self.pc.keys("30,-30")

    def test_lost_connection_fails_a_script_that_ends(self):
        with self.assertRaisesRegex(Error, "All keys and buttons were released"):
            player.Player(self.client).play({"steps": [{"do": [{"keys": "106"}, self.lose]}]})

    def test_no_connection(self):
        self.server.refuse = 404
        with self.assertRaisesRegex(Error, "input returned HTTP 404") as caught:
            self.pc.keys("106")
        self.assertEqual(caught.exception.code, 3)
        self.server.shutdown()
        self.server.server_close()
        with self.assertRaisesRegex(Error, "No input connection") as caught:
            player.Input(self.client.target, None)
        self.assertEqual(caught.exception.code, 4)


class Hold(InputTest):
    def test_key_stays_down_across_calls_until_its_release(self):
        self.pc.keys("106")
        self.assertEqual(self.server.down, {106})
        self.pc.keys("29,-29")
        self.pc.press([30])
        self.pc.mouse(buttons=1)
        self.pc.wait({"status": {"ready": True}}, settle=1)
        self.assertEqual((self.server.down, self.server.buttons), ({106}, 1))
        self.pc.keys("-106")
        self.assert_free()
        self.assertEqual(self.server.opened, 1)

    def test_key_stays_down_through_a_pause_without_traffic(self):
        self.pc.keys("106")
        time.sleep(0.6)
        self.assertEqual((self.server.down, len(self.server.messages), self.server.pongs), ({106}, 1, []))
        self.pc.keys("-106")
        self.assert_free()

    def test_key_stays_down_while_a_function_answers(self):
        self.pc.keys("106")
        seen = []

        def reaction():
            self.pc.keys("28,-28")
            seen.append(set(self.server.down))

        self.client.status = lambda deadline=None: {"ready": bool(seen)}
        self.pc.answer([({"status": {"ready": False}}, reaction)], {"status": {"ready": True}}, settle=1)
        self.assertEqual(seen, [{106}])
        self.assertEqual(self.server.down, {106})
        self.pc.keys("-106")

    def test_failed_call_releases_keys(self):
        self.pc.keys("106")
        self.assertEqual(self.server.down, {106})
        with self.assertRaises(Error):
            self.pc.wait({"status": {"ready": False}}, timeout=0.05)
        self.assertEqual(self.server.down, set())
        self.assert_free()

    def test_invalid_call_releases_keys(self):
        for call in (lambda: self.pc.keys("bogus"), lambda: self.pc.wait({})):
            self.pc.keys("106")
            with self.assertRaises(Error):
                call()
            self.assertEqual(self.server.down, set())
            self.assert_free()

    def test_key_stays_down_while_an_answer_changes_the_floppy(self):
        self.pc.keys("106")
        seen = []
        self.client.status = lambda deadline=None: {"ready": bool(seen)}
        with patch.object(media, "change_floppy", lambda client, mount: seen.append(set(self.server.down))):
            self.pc.answer([({"status": {"ready": False}}, [{"floppy": None}])], {"status": {"ready": True}}, settle=1)
        self.assertEqual(seen, [{106}])
        self.pc.keys("-106")

    def test_restart_before_a_nested_call_fails_the_outer_call(self):
        seen = []
        uptime = [5000]

        def reaction():
            uptime[0] = 10
            self.pc.keys("28,-28")
            seen.append(True)

        self.client.status = lambda deadline=None: {"ready": bool(seen), "uptime_ms": uptime[0]}
        with self.assertRaisesRegex(Error, "restarted"):
            self.pc.answer([({"status": {"ready": False}}, reaction)], {"status": {"ready": True}}, settle=1)

    def test_script_file_uses_the_session_and_releases_at_its_end(self):
        self.pc.keys("106")
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, "script.json")
            path.write_text('{"steps": [{"do": [{"keys": "29"}]}]}')
            self.pc.play(path)
        self.assertEqual(self.server.down, set())
        self.assert_free()

    def test_end_of_python_releases_keys(self):
        for ending in ("", "raise SystemExit(3)", "raise ValueError"):
            self.server.log.clear()
            code = f"from edxlib import connect\npc = connect('127.0.0.1:{self.server.server_port}')\n"
            code += f"pc.keys('106')\npc.text()\n{ending}"
            subprocess.run([sys.executable, "-B", "-c", code], cwd=Path(__file__).parents[1],
                           capture_output=True, timeout=10)
            self.eventually(lambda: self.server.owner is None)
            self.assertEqual(self.server.log, ["down [106]", "text", "released"])

    def test_script_holds_across_steps_and_releases_at_its_end(self):
        player.Player(self.client).play({"steps": [
            {"do": [{"keys": "106"}]}, {"do": [{"keys": "29,-29"}]}, {"do": [{"keys": "30"}]}]})
        self.assertEqual(self.server.log, ["down [106]", "down [106]", "down [30, 106]", "released"])


class Scripts(unittest.TestCase):
    @patch.object(player, "Input")
    def test_bad_late_step_prevents_all_input(self, connect):
        for action in ({"type": "x"}, {"mouse": [0, 0, 0, 8]}, {"press": []}, {"press": [0]}, {"press": "29"},
                       {"press": [1] * 17}, {"press": [29], "hold": 60001}, {"press": [29], "repeat": 0},
                       {"press": [29], "over": 1}, {"click": 0}, {"click": 8}, {"click": True},
                       {"click": 1, "interval": -1}, {"move": [1]}, {"move": [32768, 0]}, {"to": [-1, 0]},
                       {"move": [1, 1], "to": [1, 1]}, {"drag": 1}, {"drag": 1, "move": [1, 1], "to": [1, 1]},
                       {"drag": 1, "move": [1, 1], "hold": 5}, {"keys": "29", "hold": 5}, {}):
            with self.subTest(action), self.assertRaises(Error):
                player.Player(Mock()).play({"steps": [{"do": [{"keys": "42"}]}, {"do": [action]}]})
        with self.assertRaises(Error):
            player.Player(Mock()).play({"steps": [{"do": [{"keys": "42"}]}, {"wait": "missing"}]})
        connect.assert_not_called()

    @patch.object(player, "Input")
    def test_wait_only_does_not_connect(self, connect):
        client = Mock()
        client.status.return_value = {"system": {"state": "running"}}
        script = {"steps": [{"wait": "ok"}], "conditions": {"ok": {"status": {"system.state": "running"}}}}
        with patch("time.sleep"):
            player.Player(client).play(script)
        connect.assert_not_called()
        self.assertEqual(client.status.call_count, 4)

    def test_wildcards_type_on_both_layouts(self):
        self.assertEqual(player.key_codes("*+", "de"), [42, 27, -27, -42, 27, -27])
        self.assertEqual(player.key_codes("*+", "us"), [42, 9, -9, -42, 42, 13, -13, -42])

    def test_no_late_success(self):
        client = Mock()
        with patch("time.monotonic", return_value=0) as clock, self.assertRaises(Error) as caught:
            def late_status(deadline):
                clock.return_value = deadline + 1
                return {"ready": True}

            client.status.side_effect = late_status
            player.Player(client).step({"ready": {"status": {"ready": True}}}, player.Step(1, "", [], "ready", 1, 1, []))
        self.assertEqual(caught.exception.code, 5)

    def test_absence_needs_observation(self):
        self.assertFalse(player.matches({"no_text": ["error"]}, {"error": "connection failed"}))

    def test_spot_waits_for_larger_picture(self):
        client = Mock()
        client.probe.side_effect = [{"error": "A spot lies outside the picture"},
                                      {"width": 640, "height": 480, "spots": [[0, 0, 0]]}]
        condition = {"picture": [640, 480], "spots": [{"at": [5, 455], "color": "#000000"}]}
        with patch("time.sleep"):
            player.Player(client).step({"ready": condition}, player.Step(1, "", [], "ready", 5, 1, []))
        self.assertEqual(client.probe.call_count, 2)

    def test_spots_share_probe(self):
        client = Mock()
        client.probe.return_value = {"width": 640, "height": 480, "spots": [[5, 5, 5], [255, 255, 255]]}
        condition = {"picture": [640, 480], "spots": [
            {"at": [5, 5], "color": "#000000"}, {"at": [10, 10], "color": "#ffffff"}]}
        self.assertTrue(player.matches(condition, player.sample(client, condition, None)))
        client.probe.assert_called_once_with([[3, 3, 5, 5], [8, 8, 5, 5]], None)
