import argparse
import functools
import json
import operator
import pathlib
import statistics
import sys
import time

import serial
from serial.tools import list_ports

BOARD_PORT = "/dev/cu.usbmodem2101"
RUNS = pathlib.Path(__file__).resolve().parent.parent / "storage" / "panel-lab-runs"


def parse(text):
    start = text.find("EYE ")
    body, star, check = text[start:].strip().partition("*")
    if start < 0 or not star:
        return None
    try:
        if int(check, 16) != functools.reduce(operator.xor, body.encode(), 0):
            return None
    except ValueError:
        return None
    words = body.split()
    if len(words) < 4 or not words[2].isdigit():
        return {"fault": " ".join(words[2:])}
    return {"lux": int(words[3]) / 1000, "full": "full" in words}


def find_port():
    ports = [
        port.device
        for port in list_ports.comports()
        if port.vid == 0x303A and port.device != BOARD_PORT
    ]
    if len(ports) != 1:
        sys.exit(f"expected one light reader, found {ports or 'none'}")
    return ports[0]


def record(name, seconds):
    readings, faults = [], set()
    port = serial.Serial()
    port.port, port.baudrate, port.timeout = name, 115200, 0.2
    port.open()
    port.rts = False
    port.dtr = False
    end = time.monotonic() + seconds
    pending = b""
    with port:
        port.reset_input_buffer()
        while time.monotonic() < end:
            pending += port.read(256)
            *lines, pending = pending.split(b"\n")
            for line in lines:
                reading = parse(line.decode("ascii", "replace"))
                if reading and "fault" in reading:
                    faults.add(reading["fault"])
                elif reading:
                    readings.append((round(time.time(), 3), reading))
    return readings, faults


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("label")
    parser.add_argument("--seconds", type=float, default=5)
    parser.add_argument("--port")
    parser.add_argument("--journal", type=pathlib.Path, default=RUNS / "eye.jsonl")
    arguments = parser.parse_args()
    readings, faults = record(arguments.port or find_port(), arguments.seconds)
    if not readings:
        sys.exit(f"no readings, sensor says: {', '.join(faults) or 'nothing'}")
    lux = [reading["lux"] for _, reading in readings]
    summary = {
        "label": arguments.label,
        "count": len(lux),
        "median": round(statistics.median(lux), 3),
        "min": min(lux),
        "max": max(lux),
        "full": any(reading["full"] for _, reading in readings),
    }
    with arguments.journal.open("a", encoding="utf-8") as journal:
        samples = [[at, reading["lux"]] for at, reading in readings]
        journal.write(json.dumps({**summary, "samples": samples}) + "\n")
    print(json.dumps(summary))


if __name__ == "__main__":
    main()
