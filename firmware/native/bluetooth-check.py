#!/usr/bin/env python3

import importlib.util
import json
import re
import struct
import sys
import time
import urllib.request
import zlib
from pathlib import Path

SPEC = importlib.util.spec_from_file_location("input_check", Path(__file__).with_name("input-check.py"))
INPUT = importlib.util.module_from_spec(SPEC)
LEASE_SECONDS = 10
SPEC.loader.exec_module(INPUT)

NAME_BYTES = 32
STEPS = [
    ("move", 40, 0, 1, -1, 0),
    ("wheel up", 3, 0, 0, 0, 1),
    ("left press", 1, 1, 0, 0, 0),
    ("left release", 1, 0, 0, 0, 0),
    ("right press", 1, 2, 0, 0, 0),
    ("right release", 1, 0, 0, 0, 0),
]
FN_DESCRIPTOR = (
    "05010906a1018501050719e029e71500250175019508810295017508810195057501050819012905910295017503"
    "910195067508150026ff000507190029ff8100050c7501950109b815002501810205ff0903750795018102c0"
)
FN_F1 = ["0100003A000000000002", "01000000000000000002", "01000000000000000000"]
PLAIN_F1 = ["0100003A000000000000", "01000000000000000000"]


def mouse_reports():
    INPUT.MOUSE_STEPS = STEPS
    return INPUT.mouse_reports()


def mouse_verify(path):
    text = "".join(line.ljust(80) for line in INPUT.screen_after_ready(path))
    packets = [bytes.fromhex(packet) for packet in re.findall(r"M ((?:[0-9A-F]{2} ){3}[0-9A-F]{2})", text)]
    dx = sum(INPUT.signed(p[1], p[0] & 0x10) for p in packets)
    dy = sum(INPUT.signed(p[2], p[0] & 0x20) for p in packets)
    dz = sum(INPUT.signed(p[3], p[3] & 0x80) for p in packets)
    states = []
    for packet in packets:
        if not states or states[-1] != packet[0] & 7:
            states.append(packet[0] & 7)
    print(f"     {len(packets)} PS/2 packets, sum dx {dx}, dy {dy}, wheel {dz}, buttons {states}")
    checks = [
        (dx == STEPS[0][1] and dy == STEPS[0][1], f"the Bluetooth mouse moved the Guest pointer {STEPS[0][1]} right and up"),
        (dz == -3, "wheel up three notches arrives as PS/2 wheel -3"),
        (states == [0, 1, 0, 2, 0], "left and right clicks arrive in order"),
    ]
    for ok, name in checks:
        print(f"{'ok  ' if ok else 'FAIL'} {name}")
    if not all(ok for ok, _ in checks):
        sys.exit(1)


def cut(name):
    while len(name.encode()) > NAME_BYTES:
        name = name[:-1]
    return name


def names(path, wanted):
    try:
        reply = json.loads(Path(path).read_bytes().decode("utf-8", errors="strict"))
    except (UnicodeDecodeError, json.JSONDecodeError) as problem:
        sys.exit(f"FAIL the Bluetooth status is not valid UTF-8 JSON: {problem}")
    shown = [device["name"] for device in reply["found"] + reply["paired"]]
    for name in wanted:
        expected = cut(name)
        if expected not in shown:
            sys.exit(f"FAIL {expected!r} is not among {shown}")
        print(f"ok   {name!r} arrives as {expected!r}, valid UTF-8, {len(expected.encode())} bytes")


def unpaired(path, address):
    reply = json.loads(Path(path).read_text())
    if any(device["address"] == address for device in reply["paired"]):
        sys.exit(f"FAIL {address} is in the paired list")
    print(f"ok   {address} is not in the paired list")


def collapsed(tokens):
    return [token for index, token in enumerate(tokens) if index == 0 or tokens[index - 1] != token]


def codes(base, path, wanted, seconds=15):
    tokens = []
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        with urllib.request.urlopen(base + "api/v1/screen.txt", timeout=5) as reply:
            Path(path).write_bytes(reply.read())
        tokens = collapsed("".join(line.ljust(80) for line in INPUT.screen_after_ready(path)).split())
        if tokens == wanted:
            print(f"ok   the probe saw {' '.join(tokens)}, repeats folded")
            return
        time.sleep(0.1)
    sys.exit(f"FAIL the probe saw {' '.join(tokens)}, wanted {' '.join(wanted)}")


def hold(base, code):
    browser = importlib.util.spec_from_file_location("browser", Path(__file__).parent.parent / "tools" / "browser.py")
    module = importlib.util.module_from_spec(browser)
    browser.loader.exec_module(module)
    page = module.WebSocket(base.replace("http://", "ws://") + "api/v1/input")
    page.send(f"k {code} 1")
    time.sleep(0.5)
    page.socket.close()
    print(f"ok   a browser pressed key {code} and vanished without releasing it")


def lease(base, path, code, make, wanted):
    urllib.request.urlopen(urllib.request.Request(f"{base}api/v1/input/keys?codes={code}", method="POST"), timeout=5).close()
    codes(base, path, wanted + [make])
    pressed = time.monotonic()
    codes(base, path, wanted + [make, f"{int(make, 16) | 0x80:02X}"], LEASE_SECONDS + 10)
    held = time.monotonic() - pressed
    if held < LEASE_SECONDS - 1:
        sys.exit(f"FAIL the key held by POST was released after {held:.1f} s, before the {LEASE_SECONDS} s lease")
    print(f"ok   a key held by POST was released after {held:.1f} s without a further POST")


def png_to_ppm(source, target):
    data = Path(source).read_bytes()
    position, width, height, kind, idat = 8, 0, 0, 0, b""
    while position < len(data):
        length, chunk = struct.unpack(">I4s", data[position:position + 8])
        body = data[position + 8:position + 8 + length]
        if chunk == b"IHDR":
            width, height, depth, kind, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if depth != 8 or kind not in (2, 6) or interlace:
                sys.exit(f"FAIL {source}: only 8-bit RGB or RGBA PNG without interlace")
        elif chunk == b"IDAT":
            idat += body
        position += 12 + length
    channels = 3 if kind == 2 else 4
    stride = width * channels
    raw = zlib.decompress(idat)
    previous = bytearray(stride)
    pixels = bytearray()
    for row in range(height):
        start = row * (stride + 1)
        kind_of_filter = raw[start]
        line = bytearray(raw[start + 1:start + 1 + stride])
        for index in range(stride):
            left = line[index - channels] if index >= channels else 0
            up = previous[index]
            corner = previous[index - channels] if index >= channels else 0
            if kind_of_filter == 1:
                line[index] = (line[index] + left) & 0xFF
            elif kind_of_filter == 2:
                line[index] = (line[index] + up) & 0xFF
            elif kind_of_filter == 3:
                line[index] = (line[index] + (left + up) // 2) & 0xFF
            elif kind_of_filter == 4:
                guess = left + up - corner
                near = min((abs(guess - left), 0, left), (abs(guess - up), 1, up), (abs(guess - corner), 2, corner))
                line[index] = (line[index] + near[2]) & 0xFF
        previous = line
        for x in range(width):
            pixels += line[x * channels:x * channels + 3]
    Path(target).write_bytes(f"P6\n{width} {height}\n255\n".encode() + bytes(pixels))


def main():
    command = sys.argv[1:2]
    if command == ["mouse-reports"]:
        print(mouse_reports())
    elif command == ["mouse-descriptor"]:
        print(INPUT.MOUSE_DESCRIPTOR)
    elif command == ["mouse-verify"] and len(sys.argv) == 3:
        mouse_verify(sys.argv[2])
    elif command == ["german-reports"] and len(sys.argv) == 3:
        print(INPUT.german_reports(sys.argv[2].replace("\\r", "\r")))
    elif command == ["caps-reports"]:
        print(f"{INPUT.keyboard_report(0x39, True)},{INPUT.keyboard_report(0x39, False)}")
    elif command == ["names"] and len(sys.argv) >= 4:
        names(sys.argv[2], sys.argv[3:])
    elif command == ["codes"] and len(sys.argv) >= 4:
        codes(sys.argv[2], sys.argv[3], sys.argv[4:])
    elif command == ["lease"] and len(sys.argv) >= 6:
        lease(sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5], sys.argv[6:])
    elif command == ["hold"] and len(sys.argv) == 4:
        hold(sys.argv[2], sys.argv[3])
    elif command == ["unpaired"] and len(sys.argv) == 4:
        unpaired(sys.argv[2], sys.argv[3])
    elif command == ["cut"] and len(sys.argv) == 3:
        print(cut(sys.argv[2]))
    elif command == ["a-key"] and len(sys.argv) == 3:
        print(INPUT.keyboard_report(4, sys.argv[2] == "down"))
    elif command == ["fn-descriptor"]:
        print(FN_DESCRIPTOR)
    elif command == ["fn-reports"]:
        print(",".join(FN_F1 + PLAIN_F1))
    elif command == ["ppm"] and len(sys.argv) == 4:
        png_to_ppm(sys.argv[2], sys.argv[3])
    else:
        sys.exit("Usage: bluetooth-check.py mouse-reports | mouse-descriptor | mouse-verify SCREEN.txt"
                 " | german-reports TEXT | caps-reports | a-key down|up | names STATUS.json NAME..."
                 " | fn-descriptor | fn-reports"
                 " | codes BASE SCREEN.txt CODE... | lease BASE SCREEN.txt CODE MAKE [CODE...]"
                 " | hold BASE CODE | unpaired STATUS.json ADDRESS | cut NAME | ppm IN.png OUT.ppm")


if __name__ == "__main__":
    main()
