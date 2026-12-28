import fcntl
import ipaddress
import os
import plistlib
import re
import select
import socket
import struct
import subprocess
import time
import tty
from concurrent.futures import ThreadPoolExecutor

ESPRESSIF = 0x303A
ANSWER_SECONDS = 2
SERVICE = "_esp386dx._tcp.local"
GROUP = ("224.0.0.251", 5353)
BROWSE_SECONDS = 1
BROWSE_REPEAT_SECONDS = 0.3
PTR, TXT, A, SRV = 12, 16, 1, 33
RADIOS = {"ESP32": "POE-ISO", "ESP32-S3": "S3", "": "No"}


def walk(node, serial=None):
    if node.get("idVendor") == ESPRESSIF:
        serial = node.get("USB Serial Number", serial)
    port = node.get("IOCalloutDevice")
    if port and serial:
        yield serial.upper(), port
    for child in node.get("IORegistryEntryChildren", []):
        yield from walk(child, serial)


def usb_ports():
    try:
        raw = subprocess.run(["ioreg", "-r", "-c", "IOUSBHostDevice", "-l", "-a"], capture_output=True).stdout
    except OSError:
        return {}
    return {serial: port for root in (plistlib.loads(raw) if raw else []) for serial, port in walk(root)}


def console(port):
    try:
        device = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    except OSError:
        return ""
    try:
        fcntl.flock(device, fcntl.LOCK_EX | fcntl.LOCK_NB)
        tty.setraw(device)
        os.write(device, b"status\r\nradio\r\n")
        text = b""
        end = time.monotonic() + ANSWER_SECONDS
        while (left := end - time.monotonic()) > 0 and b"Bluetooth:" not in text:
            if select.select([device], [], [], left)[0]:
                text += os.read(device, 4096)
        return re.sub(r"\x1b\[[0-9;]*m", "", text.decode(errors="replace"))
    except OSError:
        return ""
    finally:
        os.close(device)


def describe(text):
    def find(pattern):
        match = re.search(pattern, text, re.MULTILINE)
        return match.groups() if match else None

    variant = find(r"^Version: \S+ \((\S+)\)")
    chip = find(r"^(ESP32\S*) rev (v[0-9.]+)")
    display = find(r"^Display: (.*?)\s*$")
    address = find(r"^Address: ([0-9.]+)") or find(r"^Ethernet: Ready \(Link up\), ([0-9.]+)")
    radio = ""
    if variant:
        radio = "S3" if "radio-s3" in variant[0] else "POE-ISO" if "radio" in variant[0] else "No"
    if find(r"^(Wi-Fi: No radio)"):
        radio = "No"
    return {"ip": address[0] if address else "", "display": display[0] if display else "", "radio": radio,
            "chip": " ".join(chip) if chip else ""}


def name_at(packet, at):
    labels, end, hops = [], None, 0
    while True:
        length = packet[at]
        if length & 0xC0 == 0xC0:
            end = end or at + 2
            at = (length & 0x3F) << 8 | packet[at + 1]
            hops += 1
            if hops > 32:
                raise ValueError("Name loops")
        elif length == 0:
            return ".".join(labels), end or at + 1
        else:
            labels.append(packet[at + 1:at + 1 + length].decode(errors="replace"))
            at += 1 + length


def records(packet):
    _, flags, questions, answers, servers, extra = struct.unpack_from(">6H", packet)
    if not flags & 0x8000:
        return
    at = 12
    for _ in range(questions):
        at = name_at(packet, at)[1] + 4
    for _ in range(answers + servers + extra):
        name, at = name_at(packet, at)
        kind, _, _, length = struct.unpack_from(">HHIH", packet, at)
        at += 10
        if at + length > len(packet):
            raise ValueError("Record past the end")
        yield name.lower(), kind, at, length
        at += length


def announced(packet, source):
    found = {}
    hosts = {}
    for name, kind, at, length in records(packet):
        if kind == PTR and name == SERVICE:
            found.setdefault(name_at(packet, at)[0].lower(), {})
        elif kind == SRV:
            found.setdefault(name, {})["host"] = name_at(packet, at + 6)[0].lower()
        elif kind == TXT:
            text, end = found.setdefault(name, {}), at + length
            while at < end:
                key, _, value = packet[at + 1:at + 1 + packet[at]].decode(errors="replace").partition("=")
                text[key.lower()] = "".join(filter(str.isprintable, value))
                at += 1 + packet[at]
        elif kind == A and length == 4:
            hosts[name] = socket.inet_ntoa(packet[at:at + 4])
    for name, text in found.items():
        if name.endswith("." + SERVICE) and text.get("serial"):
            yield {"ip": hosts.get(text.get("host"), source),
                   "display": text.get("display", "").removeprefix("Display: "),
                   "radio": RADIOS.get(text.get("radio", ""), text.get("radio", "")),
                   "chip": " ".join(filter(None, [text.get("chip"), text.get("rev")])),
                   "serial": text["serial"].upper(), "port": ""}


def browse(group=GROUP, port=GROUP[1]):
    question = b"".join(bytes([len(label)]) + label.encode() for label in SERVICE.split(".")) + b"\0"
    found = {}
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as query:
            query.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            query.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
            query.bind(("", port))
            if ipaddress.ip_address(group[0]).is_multicast:
                query.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP,
                                 socket.inet_aton(group[0]) + socket.inet_aton("0.0.0.0"))
            query.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 255)
            asked = struct.pack(">6H", 0, 0, 1, 0, 0, 0) + question + struct.pack(">HH", PTR, 1)
            end = time.monotonic() + BROWSE_SECONDS
            again = 0
            while (now := time.monotonic()) < end:
                if now >= again:
                    query.sendto(asked, group)
                    again = now + BROWSE_REPEAT_SECONDS
                query.settimeout(max(min(end, again) - now, 0.01))
                try:
                    packet, (source, _) = query.recvfrom(9000)
                    for device in announced(packet, source):
                        found[device["serial"]] = device
                except (TimeoutError, ValueError, IndexError, struct.error):
                    continue
    except OSError:
        pass
    return found


def scan():
    ports = sorted(usb_ports().items(), key=lambda item: item[1])
    with ThreadPoolExecutor(max_workers=8) as pool:
        heard = pool.submit(browse)
        texts = list(pool.map(console, [port for _, port in ports]))
        heard = heard.result()
    devices = []
    for (serial, port), text in zip(ports, texts):
        told, own = heard.pop(serial, {}), describe(text)
        devices.append({**{key: own[key] or told.get(key, "") for key in own}, "serial": serial, "port": port})
    return {"devices": devices + sorted(heard.values(), key=lambda device: device["ip"])}
