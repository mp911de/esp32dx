import argparse
import collections
import math
import sys
import time

from bench import POWER_OFF, RUNS, BenchError, Board, Journal
from link_check import INVALID, RECEIVES, check_link, hdmi_cause

RP1_SWITCH = {500: (79, 36, 63, 24), 640: (90, 38, 73, 27), 1000: (135, 51, 111, 37)}
CLOCK_DIVIDERS, PACKETS, CLOCK_LANE = 0x08, 0x2C, 0x94
CLOCK_SWITCH, DATA_SWITCH, PHY_RESET = 0x98, 0x9C, 0xA0
PHY_INTERFACE, SKEW = 0xA4, 0xCC


def linux_timing(mbps):
    def octets(ns):
        return math.ceil(ns * mbps / 8000)

    def bits(ns):
        return math.ceil(ns * mbps / 1000)

    return {
        0x60: 0x80 | octets(500), 0x61: 0x80 | bits(40), 0x62: 0x40 | octets(300),
        0x63: 0x80 | bits(100), 0x64: 0x20 | octets(100), 0x65: 0x20 | (octets(60) + 7),
        0x70: 0x80 | octets(500), 0x71: 0x80 | (bits(50) + 20),
        0x72: 0x40 | (octets(140) + 2), 0x73: 0x80 | (bits(60) + 8),
        0x74: 0x20 | octets(100),
    }


class Bench:
    def __init__(self, board):
        self.board = board

    def reply(self, line):
        reply = self.board.ask(line)[0]
        if reply["result"] == "lost":
            raise BenchError(f"{line}: {reply}")
        return reply

    def ask(self, line):
        reply = self.reply(line)
        if reply["result"] != "ok":
            raise BenchError(f"{line}: {reply}")
        return reply

    def host(self, reg, value=None):
        data = "" if value is None else f" data={value:08x}"
        out = int(self.ask(f"hostreg reg={reg:02x}{data}")["out"], 16)
        if value is not None and out != value:
            raise BenchError(f"hostreg {reg:02x} reads {out:08x}, not {value:08x}")
        return out

    def phy(self, reg, value):
        if self.ask(f"phytime reg={reg:02x} data={value:02x}")["out"] != f"{value:02x}":
            raise BenchError(f"phytime {reg:02x} did not take {value:02x}")

    def open(self, mbps, clock, lanes=2):
        self.ask(POWER_OFF)
        self.ask(f"busopen lanes={lanes} mbps={mbps} clocklane={clock}")

    def check(self):
        self.ask("power state=on")
        return self.check_powered()

    def check_powered(self):
        self.ask("dsiw speed=lp cmd=ff data=5aa500")
        return check_link(self.reply)


def restart(bench, change=None):
    bench.host(PHY_RESET, 0x0C)
    if change:
        change()
    bench.host(PHY_RESET, 0x0D)
    bench.host(PHY_RESET, 0x0F)
    end = time.monotonic() + 1
    while bench.ask("errors").get("pll") != "1":
        if time.monotonic() > end:
            raise BenchError("the transmitter clock did not lock again")


def timing(bench, mbps):
    for reg, value in linux_timing(mbps).items():
        bench.phy(reg, value)


def switch_times(bench, mbps):
    clock_up, clock_down, data_up, data_down = RP1_SWITCH[mbps]
    bench.host(CLOCK_SWITCH, clock_down << 16 | clock_up)
    bench.host(DATA_SWITCH, data_down << 16 | data_up)


def long_switch_times(bench):
    bench.host(CLOCK_SWITCH, 0x01000200)
    bench.host(DATA_SWITCH, 0x01000200)


def escape(bench, divider):
    bench.host(CLOCK_DIVIDERS, bench.host(CLOCK_DIVIDERS) & 0xFF00 | divider)


def late_clock(bench):
    bench.host(CLOCK_LANE, 0)
    bench.ask("power state=on")
    time.sleep(0.05)
    bench.host(CLOCK_LANE, 1)


def skew(bench):
    bench.ask("power state=on")
    bench.host(SKEW, 1)
    bench.host(SKEW, 0)


def stop_wait(bench, count):
    bench.host(PHY_INTERFACE, bench.host(PHY_INTERFACE) & 0xFF | count << 8)


def as_linux(bench, mbps):
    restart(bench, lambda: timing(bench, mbps))
    switch_times(bench, mbps)
    escape(bench, 1 + mbps // 160)
    late_clock(bench)


CASES = {
    "stock": lambda bench, mbps: None,
    "transmitter restart": lambda bench, mbps: restart(bench),
    "restart, Linux timing": lambda bench, mbps: restart(
        bench, lambda: timing(bench, mbps)),
    "RP1 switch times": switch_times,
    "long switch times": lambda bench, mbps: long_switch_times(bench),
    "escape clock divider doubled": lambda bench, mbps: escape(
        bench, 2 * round(mbps / 144)),
    "stop wait 0": lambda bench, mbps: stop_wait(bench, 0),
    "stop wait 255": lambda bench, mbps: stop_wait(bench, 255),
    "clock lane LP-11 at panel reset": lambda bench, mbps: late_clock(bench),
    "no end packet": lambda bench, mbps: bench.host(
        PACKETS, bench.host(PACKETS) & ~1),
    "skew calibration": lambda bench, mbps: skew(bench),
    "clock wires swapped": lambda bench, mbps: bench.phy(0x35, 1),
    "lane 1 wires swapped": lambda bench, mbps: bench.phy(0x55, 1),
    "all as Linux": as_linux,
}


class HdmiChip:
    STATUS = frozenset(("9a", "9b", "9c", "9d", "9e", "9f", "c1"))

    def __init__(self, bench):
        self.bench = bench
        self.found = self.read()
        self.receiver = None
        self.written = False

    def send(self, words=""):
        reply = self.bench.ask(f"hdmichip{words}")
        if reply.get("complete") != "1":
            raise BenchError(f"the HDMI chip did not answer in full: {reply}")
        text = reply.get("after", reply["before"])
        return dict(pair.split(":") for pair in text.split(","))

    def read(self):
        return self.send()

    def write(self, reg, value):
        self.written = True
        now = self.send(f" reg={reg} data={value}")
        print(f"HDMI chip {reg} = {value}, reads {now}", flush=True)
        if now[reg] != value:
            raise BenchError(f"HDMI chip {reg} reads {now[reg]}, not {value}")
        return now

    def clocks_on(self):
        self.receiver = self.write("08", "ff")["41"]

    def receiver_off(self):
        self.write("41", f"{int(self.receiver, 16) | 1:02x}")

    def clocks_off(self):
        self.write("08", "00")

    def is_receiver_off(self):
        return int(self.read()["41"], 16) & 1 == 1

    def restore(self):
        if not self.written:
            return
        if self.receiver is not None:
            self.write("08", "ff")
            self.write("41", self.receiver)
        self.write("08", self.found["08"])
        now = self.read()
        changed = {reg: (self.found[reg], now[reg]) for reg in now
                   if reg not in self.STATUS and now[reg] != self.found[reg]}
        if changed:
            raise BenchError(f"the HDMI chip did not go back: {changed}")
        self.written = False
        print("HDMI chip reads as found")


def check_both(bench, journal, label):
    verdicts = []
    for mbps in (640, 1000):
        bench.open(mbps, "hs")
        verdict, detail = bench.check()
        verdicts.append(verdict)
        journal.add("link", name=label, mbps=mbps, lanes=2, verdict=verdict,
                    detail=detail)
        print(f"{label}, {mbps} Mbps: {verdict}, {detail}", flush=True)
    return verdicts


def hdmi(bench, journal, chip):
    print(f"HDMI chip as found: {chip.found}")
    if int(chip.found["41"], 16) & 1:
        raise BenchError("the receiver is already off, nothing to compare")
    untouched = check_both(bench, journal, "chip untouched")
    chip.clocks_on()
    if int(chip.receiver, 16) & 1:
        raise BenchError("the receiver is already off once the clocks run")
    on = check_both(bench, journal, "clocks on, receiver on")
    chip.receiver_off()
    off = check_both(bench, journal, "clocks on, receiver off")
    stayed = chip.is_receiver_off()
    chip.clocks_off()
    if chip.is_receiver_off():
        check_both(bench, journal, "clocks off, receiver off")
    else:
        print("41 bit 0 reads 0 with the clocks off, that state is not tested")
    chip.restore()
    restored = check_both(bench, journal, "restored")
    cause = hdmi_cause(untouched + on, off, restored, stayed)
    journal.add("cause", name="receiver off", cause=cause)
    print(f"RESULT {cause}")
    return RECEIVES in untouched + on + off + restored


def link(bench, journal, chip, receiver_off):
    if receiver_off:
        chip.clocks_on()
        chip.receiver_off()
    arrived, totals = [], collections.Counter()
    for mbps in (500, 1000):
        for clock in ("hs", "stops"):
            for name, change in CASES.items():
                if clock == "stops" and name in (
                        "clock lane LP-11 at panel reset", "all as Linux"):
                    continue
                bench.open(mbps, clock)
                change(bench, mbps)
                powered = bench.ask("status")["powered"] == "1"
                verdict, detail = bench.check_powered() if powered else bench.check()
                totals[verdict] += 1
                journal.add("link", name=name, mbps=mbps, clock=clock, lanes=2,
                            receiver_off=receiver_off, verdict=verdict, detail=detail)
                if verdict == RECEIVES or "fast 0/3" not in detail:
                    arrived.append((name, mbps, clock, detail))
                if verdict == INVALID or name == "stock" or verdict == RECEIVES:
                    print(f"{name}, {mbps}, clock {clock}: {verdict}, {detail}",
                          flush=True)
    if receiver_off and not chip.is_receiver_off():
        raise BenchError("the receiver came back on, this run proves nothing")
    print(f"RESULT {dict(totals)}, not plainly refused: {arrived or 'none'}")
    return bool(arrived)


def main():
    top = argparse.ArgumentParser(description="Does a fast packet reach the panel")
    top.add_argument("part", choices=["read", "hdmi", "link"])
    top.add_argument("--receiver-off", action="store_true",
                     help="run the link part with the HDMI receiver off")
    top.add_argument("--port", default="/dev/cu.usbmodem2101")
    arguments = top.parse_args()
    journal = Journal(RUNS / time.strftime("fast-%Y%m%d-%H%M%S.jsonl"))
    print(f"journal {journal.path}")
    board = Board(journal, arguments.port)
    bench = Bench(board)
    chip, code = None, 2
    try:
        chip = HdmiChip(bench)
        if arguments.part == "read":
            print(chip.found)
            code = 0
        else:
            found = (hdmi(bench, journal, chip) if arguments.part == "hdmi"
                     else link(bench, journal, chip, arguments.receiver_off))
            code = 0 if found else 1
    except BenchError as error:
        print(f"STOPPED {error}", file=sys.stderr)
    finally:
        try:
            if chip:
                chip.restore()
        except BenchError as error:
            code = 2
            print(f"RESTORE FAILED {error}. Cut the board power", file=sys.stderr)
        finally:
            print("panel power off", board.ask(POWER_OFF)[0]["result"])
    return code


if __name__ == "__main__":
    sys.exit(main())
