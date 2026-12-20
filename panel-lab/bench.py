import argparse
import contextlib
import glob
import json
import pathlib
import random
import re
import shutil
import socket
import statistics
import subprocess
import sys
import time

import serial

from link_check import RECEIVES, allowed_claim, check_link

HERE = pathlib.Path(__file__).resolve().parent
RUNS = HERE.parent / "storage" / "panel-lab-runs"
OPENOCD = pathlib.Path.home() / ".espressif/tools/openocd-esp32"
POWER_OFF = "power state=off"
CHANGING = {"uptime_us", "frames", "clockbusy", "lane0busy", "lane1busy", "raw"}
RESTART = re.compile(r"ESP-ROM:|BENCH waits for commands|Guru Meditation")
COLOR = re.compile(r"\x1b\[[0-9;]*m")


class BenchError(Exception):
    pass


class Journal:
    def __init__(self, path):
        path.parent.mkdir(parents=True, exist_ok=True)
        self.path = path
        self.file = path.open("a", encoding="utf-8")

    def add(self, kind, **fields):
        entry = {"time": round(time.time(), 3), "kind": kind, **fields}
        self.file.write(json.dumps(entry) + "\n")
        self.file.flush()


def parse_reply(text):
    head, _, why = text.partition(" why=")
    words = head.split()
    reply = {"result": words[2] if len(words) > 2 else "broken"}
    for word in words[3:]:
        key, _, value = word.partition("=")
        reply[key] = value
    if why:
        reply["why"] = why
    return reply


def time_limit(line):
    words = dict(word.split("=", 1) for word in line.split() if "=" in word)
    if line.startswith("run "):
        return 120 * (int(words.get("to", 10)) + 1)
    if line.startswith("touch "):
        return 5 + int(words.get("count", 1)) * 0.05
    return 8


class Board:
    def __init__(self, journal, port=None):
        names = [port] if port else sorted(glob.glob("/dev/cu.usbmodem*"))
        if not names:
            raise BenchError("no /dev/cu.usbmodem* port")
        if len(names) > 1:
            raise BenchError(f"more than one port, choose with --port: {names}")
        self.journal = journal
        self.port = serial.Serial()
        self.port.port, self.port.baudrate = names[0], 115200
        self.port.timeout, self.port.write_timeout = 0.05, 2
        self.port.exclusive = True
        self.port.open()
        self.port.rts = False
        self.port.dtr = False
        self.next_id = random.randrange(1, 1_000_000) * 1000
        self.port.write(b"\n")
        self.listen(0.2)

    def log(self, text):
        if text:
            self.journal.add("log", text=text)
            if RESTART.search(text):
                raise BenchError(f"the board restarted: {text}")

    def line(self):
        data = self.port.readline()
        while data and not data.endswith(b"\n"):
            more = self.port.readline()
            if not more:
                break
            data += more
        return COLOR.sub("", data.decode("utf-8", "replace")).strip()

    def listen(self, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            text = self.line()
            if text and not text.startswith("#R "):
                with contextlib.suppress(BenchError):
                    self.log(text)

    def ask(self, line, keep=True):
        self.next_id += 1
        mark = f"#R {self.next_id} "
        limit = time_limit(line)
        started = time.perf_counter()
        raw, problem = None, None
        self.port.write(f"{self.next_id} {line}\n".encode())
        while raw is None and problem is None:
            if time.perf_counter() - started > limit:
                problem = f"no reply in {limit:g} s"
                break
            text = self.line()
            if mark in text + " ":
                raw = text[text.index(mark.strip()):]
            else:
                try:
                    self.log(text)
                except BenchError as error:
                    problem = str(error)
        spent = (time.perf_counter() - started) * 1000
        reply = parse_reply(raw) if raw else {"result": "lost", "why": problem}
        if keep:
            self.journal.add(
                "request", line=line, reply=reply, raw=raw, ms=round(spent, 2)
            )
        return reply, spent


def capture(camera, path):
    if not shutil.which("ffmpeg"):
        raise BenchError("ffmpeg is missing")
    command = [
        "ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
        "-f", "avfoundation", "-framerate", "30", "-i", f"{camera}:none",
        "-ss", "2", "-frames:v", "1", "-update", "1", str(path),
    ]
    done = subprocess.run(
        command, capture_output=True, text=True, timeout=60, check=False
    )
    if done.returncode or not path.exists():
        raise BenchError(f"camera failed: {done.stderr.strip()[-300:]}")


def take_photo(journal, arguments, label):
    name = re.sub(r"[^a-z0-9]+", "-", label.lower()).strip("-") or "photo"
    if not arguments.camera:
        journal.add("photo", label=label, by="Mark", file=None)
        print(f"LOOK NOW {arguments.look} s, photo by Mark: {label}")
        time.sleep(arguments.look)
        return
    stamp = time.strftime("%H%M%S")
    path = journal.path.with_name(f"{journal.path.stem}-{stamp}-{name}.jpg")
    try:
        capture(arguments.camera, path)
        journal.add("photo", label=label, by="camera", file=path.name)
        print(f"photo {path}")
    except (BenchError, subprocess.TimeoutExpired) as error:
        journal.add("photo", label=label, by="camera", file=None, why=str(error))
        print(f"photo failed: {error}")


def perform(board, arguments, item):
    kind, value = item
    if kind == "wait":
        board.journal.add("wait", ms=value)
        board.listen(value / 1000)
        return None
    if kind == "photo":
        take_photo(board.journal, arguments, value)
        return None
    reply, spent = board.ask(value)
    shown = " ".join(f"{k}={v}" for k, v in reply.items() if k != "result")
    print(f"{reply['result']:5} {spent:8.1f} ms  {value}  {shown[:400]}")
    if reply["result"] == "lost":
        raise BenchError(f"stopped at: {value}: {reply['why']}")
    return reply


def check_before_video(board, name, claim):
    verdict, detail = check_link(lambda line: board.ask(line)[0])
    claim = allowed_claim(verdict, claim)
    board.journal.add("link", name=name, verdict=verdict, detail=detail,
                      rules_out=claim)
    print(f"LINK {verdict}, {detail}\n   a black result rules out: {claim}")


def read_try(path):
    notes, items = {}, []
    for text in path.read_text(encoding="utf-8").splitlines():
        text = text.strip()
        if text.startswith("#"):
            key, _, value = text[1:].partition(":")
            notes[key.strip()] = value.strip()
        elif text.startswith("wait "):
            items.append(("wait", int(text[5:])))
        elif text.startswith("photo "):
            items.append(("photo", text[6:]))
        elif text:
            items.append(("request", text))
    missing = {"expect", "rules-out"} - notes.keys()
    if missing:
        raise BenchError(f"{path.name} lacks {', '.join(sorted(missing))}")
    if not items or items[0] != ("request", POWER_OFF):
        raise BenchError(f"{path.name} must start with: {POWER_OFF}")
    return notes, items


def command_try(journal, arguments):
    tries = [(path.stem, *read_try(path)) for path in arguments.files]
    board = Board(journal, arguments.port)
    for name, notes, items in tries:
        journal.add("try", name=name, expect=notes["expect"],
                    rules_out=notes["rules-out"], source=notes.get("source"))
        print(f"== {name}\n   expect: {notes['expect']}")
        refused, checked = 0, False
        for item in items:
            if not checked and str(item[1]).startswith("video "):
                check_before_video(board, name, notes["rules-out"])
                checked = True
            reply = perform(board, arguments, item)
            refused += reply is not None and reply["result"] != "ok"
        journal.add("try-end", name=name, not_ok=refused)


def command_send(journal, arguments):
    board = Board(journal, arguments.port)
    journal.add("try", name="send", expect=arguments.expect,
                rules_out=arguments.rules_out, source=None)
    checked = False
    for line in arguments.lines:
        kind, _, rest = line.partition(" ")
        if kind == "wait":
            perform(board, arguments, ("wait", int(rest)))
        elif kind == "photo":
            perform(board, arguments, ("photo", rest))
        else:
            if kind == "video" and not checked:
                check_before_video(board, "send", arguments.rules_out)
                checked = True
            perform(board, arguments, ("request", line))


def command_link(journal, arguments):
    board = Board(journal, arguments.port)
    answer = (lambda line: board.ask(line)[0])
    verdicts = []
    try:
        for mbps in arguments.mbps:
            for lanes in (2, 1):
                answer(POWER_OFF)
                power = answer("power state=on")
                if answer("status").get("powered") != "1":
                    raise BenchError(f"the panel has no power: {power}")
                for line in (f"busopen lanes={lanes} mbps={mbps} clocklane=hs",
                             "dsiw speed=lp cmd=ff data=5aa500"):
                    reply = answer(line)
                    if reply["result"] != "ok":
                        raise BenchError(f"{line}: {reply}")
                verdict, detail = check_link(answer)
                verdicts.append(verdict)
                journal.add("link", name=arguments.name, mbps=mbps, lanes=lanes,
                            verdict=verdict, detail=detail)
                print(f"{arguments.name} {mbps} Mbps, {lanes} lanes: {verdict}, "
                      f"{detail}")
    finally:
        print("panel power off", answer(POWER_OFF)["result"])
    return 0 if RECEIVES in verdicts else 1


def command_seen(journal, arguments):
    journal.add("seen", by="Mark", text=arguments.text, file=arguments.file)


def replay_items(path, name):
    entries = [json.loads(text) for text in path.read_text("utf-8").splitlines()]
    if name:
        starts = [i for i, e in enumerate(entries)
                  if e["kind"] == "try" and e["name"] == name]
        if not starts:
            raise BenchError(f"no try named {name}")
        rest = entries[starts[-1] + 1:]
        end = next((i for i, e in enumerate(rest) if e["kind"] == "try"), len(rest))
        entries = rest[:end]
    offs = [i for i, e in enumerate(entries) if e.get("line") == POWER_OFF]
    if not offs:
        raise BenchError(f"no '{POWER_OFF}' to start from")
    return [e for e in entries[offs[-1]:]
            if e["kind"] in ("request", "wait", "photo")]


def differences(old, new):
    keys = (old.keys() | new.keys()) - CHANGING
    return {k: [old.get(k), new.get(k)] for k in sorted(keys)
            if old.get(k) != new.get(k)}


def command_replay(journal, arguments):
    entries = replay_items(arguments.recorded, arguments.name)
    board = Board(journal, arguments.port)
    total = 0
    for turn in range(1, arguments.times + 1):
        journal.add("replay", of=arguments.recorded.name, name=arguments.name,
                    turn=turn)
        print(f"== replay {turn} of {arguments.times}")
        for entry in entries:
            kind = entry["kind"]
            value = entry[{"request": "line", "wait": "ms", "photo": "label"}[kind]]
            reply = perform(board, arguments, (kind, value))
            changed = differences(entry["reply"], reply) if reply else {}
            if changed:
                total += 1
                journal.add("difference", turn=turn, line=value, changed=changed)
                print(f"      DIFFERS {changed}")
    print(f"{total} replies differ")
    return 1 if total else 0


def spread(name, times, lost):
    times = sorted(times)
    result = {
        "transport": name, "count": len(times), "lost": lost,
        "min_ms": round(times[0], 3), "median_ms": round(statistics.median(times), 3),
        "p95_ms": round(times[int(0.95 * (len(times) - 1))], 3),
        "max_ms": round(times[-1], 3),
    }
    print(json.dumps(result))
    return result


def command_rtt(journal, arguments):
    board = Board(journal, arguments.port)
    times, lost = [], 0
    for _ in range(arguments.count):
        reply, spent = board.ask(arguments.line, keep=False)
        if reply["result"] == "ok":
            times.append(spent)
        else:
            lost += 1
    if not times:
        raise BenchError("every request was lost or refused")
    journal.add("rtt", line=arguments.line,
                **spread("usb-serial-lines", times, lost))


def openocd_ask(link, text):
    started = time.perf_counter()
    link.sendall(text.encode() + b"\x1a")
    data = b""
    while not data.endswith(b"\x1a"):
        more = link.recv(4096)
        if not more:
            raise BenchError("openocd closed the link")
        data += more
    spent = (time.perf_counter() - started) * 1000
    return data[:-1].decode("utf-8", "replace"), spent


def openocd_connect(process):
    for _ in range(100):
        if process.poll() is not None:
            raise BenchError("openocd stopped, see its log")
        with contextlib.suppress(OSError):
            return socket.create_connection(("127.0.0.1", 6666), 10)
        time.sleep(0.1)
    raise BenchError("openocd did not open port 6666")


def command_jtag(journal, arguments):
    homes = sorted(OPENOCD.glob("*/openocd-esp32"))
    if not homes:
        raise BenchError("no openocd under ~/.espressif/tools")
    board = Board(journal, arguments.port)
    state, _ = board.ask("status")
    if state.get("bus") != "1":
        raise BenchError("open the DSI bus first, its registers have no clock now")
    before, _ = board.ask("ping")
    log_path = journal.path.with_suffix(".openocd.txt")
    with log_path.open("w", encoding="utf-8") as log:
        process = subprocess.Popen(
            [str(homes[-1] / "bin/openocd"),
             "-s", str(homes[-1] / "share/openocd/scripts"),
             "-c", "gdb_port disabled", "-c", "telnet_port disabled",
             "-f", "board/esp32p4-builtin.cfg"],
            stdout=log, stderr=subprocess.STDOUT)
        times, lost, value = [], 0, ""
        try:
            with openocd_connect(process) as link:
                for _ in range(arguments.count):
                    value, spent = openocd_ask(
                        link, f"read_memory 0x{arguments.address:08x} 32 1")
                    if value.strip().startswith("0x"):
                        times.append(spent)
                    else:
                        lost += 1
        finally:
            process.terminate()
            process.wait(10)
    after, _ = board.ask("ping")
    alive = int(after.get("uptime_us", 0)) > int(before["uptime_us"])
    print(f"last value {value.strip()}, firmware kept running: {alive}")
    if not times:
        raise BenchError(f"no register read worked, see {log_path}")
    journal.add("rtt", address=f"0x{arguments.address:08x}", alive=alive,
                **spread("openocd-usb-jtag", times, lost))


def command_photo(journal, arguments):
    if not arguments.camera:
        raise BenchError("name a camera with --camera, see: bench.py cameras")
    take_photo(journal, arguments, arguments.label)


def list_cameras():
    done = subprocess.run(
        ["ffmpeg", "-hide_banner", "-f", "avfoundation", "-list_devices", "true",
         "-i", ""], capture_output=True, text=True, timeout=20, check=False)
    for text in done.stderr.splitlines():
        if "audio devices" in text:
            break
        if re.search(r"\] \[\d+\] ", text):
            print(text.split("] ", 1)[1])


def parser():
    top = argparse.ArgumentParser(description="Remote bench for the 10.1 inch panel")
    top.add_argument("--port")
    top.add_argument("--journal", type=pathlib.Path)
    top.add_argument("--camera", help="name or number from: bench.py cameras")
    top.add_argument("--look", type=float, default=10,
                     help="seconds to look when there is no camera")
    commands = top.add_subparsers(dest="command", required=True)
    one = commands.add_parser("try", help="run try files")
    one.add_argument("files", type=pathlib.Path, nargs="+")
    one.set_defaults(act=command_try)
    one = commands.add_parser("send", help="send single commands")
    one.add_argument("--expect", required=True)
    one.add_argument("--rules-out", required=True)
    one.add_argument("lines", nargs="+")
    one.set_defaults(act=command_send)
    one = commands.add_parser("link", help="check that fast packets arrive")
    one.add_argument("name", help="the connected display, for example 7-inch")
    one.add_argument("--mbps", type=int, nargs="+", default=[640, 1000])
    one.set_defaults(act=command_link)
    one = commands.add_parser("replay", help="send a journal again from power off")
    one.add_argument("recorded", type=pathlib.Path)
    one.add_argument("--name", help="one try of the journal, else its last power off")
    one.add_argument("--times", type=int, default=1)
    one.set_defaults(act=command_replay)
    one = commands.add_parser("seen", help="note what Mark saw or photographed")
    one.add_argument("text")
    one.add_argument("--file")
    one.set_defaults(act=command_seen)
    one = commands.add_parser("photo", help="take one camera frame")
    one.add_argument("label")
    one.set_defaults(act=command_photo)
    one = commands.add_parser("rtt", help="measure the serial round trip")
    one.add_argument("--count", type=int, default=1000)
    one.add_argument("--line", default="ping")
    one.set_defaults(act=command_rtt)
    one = commands.add_parser("jtag", help="measure register reads over USB JTAG")
    one.add_argument("--count", type=int, default=1000)
    one.add_argument("--address", type=lambda text: int(text, 16),
                     default=0x500A00B0)
    one.set_defaults(act=command_jtag)
    commands.add_parser("cameras", help="list cameras")
    return top


def main():
    arguments = parser().parse_args()
    if arguments.command == "cameras":
        list_cameras()
        return 0
    path = arguments.journal or RUNS / time.strftime("bench-%Y%m%d-%H%M%S.jsonl")
    journal = Journal(path)
    print(f"journal {path}")
    try:
        return arguments.act(journal, arguments) or 0
    except (BenchError, OSError, serial.SerialException) as error:
        journal.add("stopped", why=str(error))
        print(f"STOPPED {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
