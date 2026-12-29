import base64
import hashlib
import json
import os
import select
import socket
import time
from contextlib import contextmanager

from .service import Error, remaining

GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
TEXT, CLOSE, PING, PONG = 1, 8, 9, 10
CLOSE_SECONDS = 3
KEEP_ALIVE = {"TCP_KEEPIDLE": 5, "TCP_KEEPALIVE": 5, "TCP_KEEPINTVL": 1, "TCP_KEEPCNT": 5}


@contextmanager
def failing(message):
    try:
        yield
    except (OSError, ValueError) as exc:
        if isinstance(exc, socket.timeout) and not exc.errno:
            raise Error("Deadline expired.", 5) from exc
        raise Error(message, 4) from exc


def lost():
    return failing("The input connection was lost. All keys and buttons were released.")


class Input:
    def __init__(self, target, deadline):
        self.data = bytearray()
        self.text = bytearray()
        self.last = 0
        with failing(f"No input connection to {target.host}:{target.port}."):
            self.socket = socket.create_connection((target.host, target.port), remaining(deadline))
            try:
                self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
                for name, value in KEEP_ALIVE.items():
                    if hasattr(socket, name):
                        self.socket.setsockopt(socket.IPPROTO_TCP, getattr(socket, name), value)
                self._upgrade(target, deadline)
                self._answer("ready", deadline)
            except BaseException:
                self.socket.close()
                raise

    def run(self, steps, deadline):
        self.last += 1
        with lost():
            self._send(TEXT, json.dumps({"id": self.last, "do": steps}, separators=(",", ":")).encode(), deadline)
            self._answer("done", deadline)

    def check(self, deadline):
        with lost():
            while select.select([self.socket], [], [], 0)[0]:
                self._receive(deadline)
                while self._message(deadline) is not None:
                    pass

    def close(self):
        deadline = time.monotonic() + CLOSE_SECONDS
        with self.socket:
            try:
                self._send(CLOSE, b"", deadline)
                while self.socket.recv(4096):
                    self.socket.settimeout(remaining(deadline))
            except socket.timeout as exc:
                raise Error("Deadline expired.", 5) from exc
            except OSError:
                pass

    def _upgrade(self, target, deadline):
        key = base64.b64encode(os.urandom(16)).decode()
        self.socket.sendall((f"GET /api/v1/input HTTP/1.1\r\nHost: {target.host}:{target.port}\r\n"
                             "Upgrade: websocket\r\nConnection: Upgrade\r\n"
                             f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())
        while b"\r\n\r\n" not in self.data:
            self._receive(deadline)
        head, _, self.data = self.data.partition(b"\r\n\r\n")
        first, *lines = head.decode("latin-1").split("\r\n")
        status, _, reason = first.partition(" ")[2].partition(" ")
        if status != "101":
            raise Error(f"input returned HTTP {status}. {reason}", 3 if int(status) < 500 else 4, http_status=int(status))
        headers = {name.lower(): value.strip() for name, _, value in (line.partition(":") for line in lines)}
        if headers.get("sec-websocket-accept") != base64.b64encode(hashlib.sha1((key + GUID).encode()).digest()).decode():
            raise ValueError("Unexpected handshake")

    def _answer(self, expected, deadline):
        while True:
            while (message := self._message(deadline)) is None:
                self._receive(deadline)
            if message.get("id", self.last) == self.last:
                if "error" in message:
                    raise Error(str(message["error"]), 3)
                if message.get(expected) is True:
                    return

    def _message(self, deadline):
        while frame := self._frame():
            head, payload = frame
            kind = head & 15
            if kind == PING:
                self._send(PONG, payload, deadline)
            elif kind == CLOSE:
                raise ConnectionError("Closed by the Device")
            elif kind in (0, TEXT):
                self.text += payload
                if head & 128:
                    text, self.text = self.text, bytearray()
                    message = json.loads(text)
                    if not isinstance(message, dict):
                        raise ValueError("Expected a JSON object")
                    return message
        return None

    def _frame(self):
        data = self.data
        if len(data) < 2:
            return None
        size = data[1]
        at = {126: 4, 127: 10}.get(size, 2)
        if size > 127:
            raise ValueError("Masked frame from the Device")
        if len(data) < at:
            return None
        if at > 2:
            size = int.from_bytes(data[2:at], "big")
        if len(data) < at + size:
            return None
        frame = data[0], bytes(data[at:at + size])
        del data[:at + size]
        return frame

    def _receive(self, deadline):
        self.socket.settimeout(remaining(deadline))
        chunk = self.socket.recv(4096)
        if not chunk:
            raise ConnectionError("Closed by the Device")
        self.data += chunk

    def _send(self, kind, payload, deadline):
        size = len(payload)
        length = bytes([128 | size]) if size < 126 else b"\xfe" + size.to_bytes(2, "big")
        mask = os.urandom(4)
        self.socket.settimeout(remaining(deadline))
        self.socket.sendall(bytes([128 | kind]) + length + mask +
                            bytes(byte ^ mask[index % 4] for index, byte in enumerate(payload)))
