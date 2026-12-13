"""Expected scan codes: Set 1 of Microsoft's USB HID to PS/2 Scan Code Translation Table, not the module's table."""

import re
import sys
from pathlib import Path

E0 = 0xE0

KEYS = [
    *[(usage, [code]) for usage, code in zip(range(0x04, 0x1E), [
        0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
        0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C])],
    *[(usage, [code]) for usage, code in zip(range(0x1E, 0x28), range(0x02, 0x0C))],
    (0x28, [0x1C]), (0x29, [0x01]), (0x2A, [0x0E]), (0x2B, [0x0F]), (0x2C, [0x39]),
    (0x2D, [0x0C]), (0x2E, [0x0D]), (0x2F, [0x1A]), (0x30, [0x1B]), (0x32, [0x2B]),
    (0x33, [0x27]), (0x34, [0x28]), (0x35, [0x29]), (0x36, [0x33]), (0x37, [0x34]),
    (0x38, [0x35]), (0x39, [0x3A]),
    *[(usage, [code]) for usage, code in zip(range(0x3A, 0x44), range(0x3B, 0x45))],
    (0x44, [0x57]), (0x45, [0x58]),
    (0x46, "print"), (0x47, [0x46]), (0x48, "pause"),
    (0x49, [E0, 0x52]), (0x4A, [E0, 0x47]), (0x4B, [E0, 0x49]), (0x4C, [E0, 0x53]),
    (0x4D, [E0, 0x4F]), (0x4E, [E0, 0x51]), (0x4F, [E0, 0x4D]), (0x50, [E0, 0x4B]),
    (0x51, [E0, 0x50]), (0x52, [E0, 0x48]), (0x53, [0x45]), (0x54, [E0, 0x35]),
    (0x55, [0x37]), (0x56, [0x4A]), (0x57, [0x4E]), (0x58, [E0, 0x1C]),
    (0x59, [0x4F]), (0x5A, [0x50]), (0x5B, [0x51]), (0x5C, [0x4B]), (0x5D, [0x4C]),
    (0x5E, [0x4D]), (0x5F, [0x47]), (0x60, [0x48]), (0x61, [0x49]), (0x62, [0x52]),
    (0x63, [0x53]), (0x64, [0x56]), (0x65, [E0, 0x5D]),
    (0xE0, [0x1D]), (0xE1, [0x2A]), (0xE2, [0x38]), (0xE3, [E0, 0x5B]),
    (0xE4, [E0, 0x1D]), (0xE5, [0x36]), (0xE6, [E0, 0x38]), (0xE7, [E0, 0x5C]),
]

MOUSE_DESCRIPTOR = (
    "05010902A10185020901A10005091901291015002501951075018102050116018026FF"
    "7F751095020930093181061581257F7508950109388106050C0A380295018106C0C0"
)

MOUSE_STEPS = [
    ("high-rate move", 300, 0, 1, -1, 0),
    ("wheel up", 3, 0, 0, 0, 1),
    ("left press", 1, 1, 0, 0, 0),
    ("left release", 1, 0, 0, 0, 0),
    ("right press", 1, 2, 0, 0, 0),
    ("right release", 1, 0, 0, 0, 0),
]


SHIFT = 0x02
ALTGR = 0x40
GERMAN = {
    **{chr(ord("a") + i): (0, 0x04 + i) for i in range(26)},
    **{chr(ord("A") + i): (SHIFT, 0x04 + i) for i in range(26)},
    "y": (0, 0x1D), "z": (0, 0x1C), "Y": (SHIFT, 0x1D), "Z": (SHIFT, 0x1C),
    **{str((i + 1) % 10): (0, 0x1E + i) for i in range(10)},
    **{c: (SHIFT, 0x1E + i) for i, c in enumerate('!"\u00a7$%&/()=')},
    "{": (ALTGR, 0x24), "[": (ALTGR, 0x25), "]": (ALTGR, 0x26), "}": (ALTGR, 0x27),
    "\\": (ALTGR, 0x2D), "?": (SHIFT, 0x2D), "@": (ALTGR, 0x14),
    "+": (0, 0x30), "*": (SHIFT, 0x30), "~": (ALTGR, 0x30),
    "#": (0, 0x32), "'": (SHIFT, 0x32),
    ",": (0, 0x36), ";": (SHIFT, 0x36), ".": (0, 0x37), ":": (SHIFT, 0x37),
    "-": (0, 0x38), "_": (SHIFT, 0x38),
    "<": (0, 0x64), ">": (SHIFT, 0x64), "|": (ALTGR, 0x64),
    " ": (0, 0x2C), "\r": (0, 0x28),
}


def german_reports(text):
    reports = []
    for character in text:
        modifiers, usage = GERMAN[character]
        reports += [f"{modifiers:02X}00000000000000", f"{modifiers:02X}00{usage:02X}0000000000"]
        reports += [f"{modifiers:02X}00000000000000", "0000000000000000"]
    return ",".join(reports)


def keyboard_report(usage, down):
    modifiers = (1 << (usage - 0xE0)) if usage >= 0xE0 and down else 0
    key = usage if usage < 0xE0 and down else 0
    return f"{modifiers:02X}00{key:02X}0000000000"


def keyboard_reports():
    reports = []
    for usage, _ in KEYS:
        reports += [keyboard_report(usage, True), keyboard_report(usage, False)]
    return ",".join(reports)


def expected_scan_codes():
    codes = []
    for _, make in KEYS:
        if make == "print":
            codes += [E0, 0x2A, E0, 0x37, E0, 0xB7, E0, 0xAA]
        elif make == "pause":
            codes += [0xE1, 0x1D, 0x45, 0xE1, 0x9D, 0xC5]
        else:
            codes += make + make[:-1] + [make[-1] | 0x80]
    return codes


def screen_after_ready(path):
    lines = Path(path).read_text(errors="replace").splitlines()
    if "READY" not in [line.strip() for line in lines]:
        sys.exit(f"FAIL {path}: the probe never printed READY")
    start = [line.strip() for line in lines].index("READY")
    return lines[start + 1:]


def keyboard_verify(path):
    tokens = "".join(
        line.ljust(80) for line in screen_after_ready(path)
    ).split()
    got = [int(token, 16) for token in tokens]
    wanted = expected_scan_codes()
    if got != wanted:
        index = next((i for i, (a, b) in enumerate(zip(got, wanted)) if a != b), min(len(got), len(wanted)))
        sys.exit(f"FAIL scan codes differ at byte {index}: got {' '.join(f'{c:02X}' for c in got[index:index + 8])},"
                 f" wanted {' '.join(f'{c:02X}' for c in wanted[index:index + 8])}")
    print(f"ok   {len(KEYS)} keys, {len(wanted)} scan code bytes as in the Set 1 table")


def mouse_reports():
    reports = []
    for _, count, buttons, dx, dy, wheel in MOUSE_STEPS:
        report = (bytes([2, buttons, 0]) + dx.to_bytes(2, "little", signed=True)
                  + dy.to_bytes(2, "little", signed=True) + wheel.to_bytes(1, "little", signed=True) + b"\0")
        reports.append(report.hex().upper() + (f"*{count}" if count > 1 else ""))
    return ",".join(reports)


def signed(value, sign):
    return value - 256 if sign else value


def mouse_verify(path, log):
    text = "".join(line.ljust(80) for line in screen_after_ready(path))
    packets = [bytes.fromhex(packet) for packet in re.findall(r"M ((?:[0-9A-F]{2} ){3}[0-9A-F]{2})", text)]
    if not packets:
        sys.exit("FAIL no mouse packet reached the Guest")
    dx = sum(signed(p[1], p[0] & 0x10) for p in packets)
    dy = sum(signed(p[2], p[0] & 0x20) for p in packets)
    dz = sum(signed(p[3], p[3] & 0x80) for p in packets)
    states = []
    for packet in packets:
        if not states or states[-1] != packet[0] & 7:
            states.append(packet[0] & 7)
    reports = sum(step[1] for step in MOUSE_STEPS)
    events = len(re.findall(r"^Input mouse: ", Path(log).read_text(), re.MULTILINE))
    print(
        f"     {len(packets)} PS/2 packets, sum dx {dx}, dy {dy}, wheel {dz}, buttons {states},"
        f" {events} events from {reports} reports"
    )
    checks = [
        (dx == 300 and dy == 300, "movement arrives whole: 300 right, 300 up"),
        (dz == -3, "wheel up three notches arrives as PS/2 wheel -3"),
        (
            states == [0, 1, 0, 2, 0] and all(p[0] & 0xC8 == 0x08 for p in packets),
            "left and right clicks arrive in order, none merged away",
        ),
        (events * 5 < reports, "high-rate reports coalesced to under a fifth"),
    ]
    failed = [name for ok, name in checks if not ok]
    for ok, name in checks:
        print(f"{'ok  ' if ok else 'FAIL'} {name}")
    if failed:
        sys.exit(1)


def main():
    command = sys.argv[1:2]
    if command == ["keyboard-reports"]:
        print(keyboard_reports())
    elif command == ["keyboard-verify"] and len(sys.argv) == 3:
        keyboard_verify(sys.argv[2])
    elif command == ["german-reports"] and len(sys.argv) == 3:
        print(german_reports(sys.argv[2].replace("\\r", "\r")))
    elif command == ["mouse-descriptor"]:
        print(MOUSE_DESCRIPTOR)
    elif command == ["mouse-reports"]:
        print(mouse_reports())
    elif command == ["mouse-verify"] and len(sys.argv) == 4:
        mouse_verify(sys.argv[2], sys.argv[3])
    else:
        sys.exit("Usage: input-check.py keyboard-reports | keyboard-verify SCREEN.txt | mouse-descriptor"
                 " | mouse-reports | mouse-verify SCREEN.txt LOG")


if __name__ == "__main__":
    main()
