import argparse
import sys
import termios
import time
import tty
from contextlib import contextmanager

from bench import POWER_OFF, RUNS, Board, Journal
from fast_test import Bench
from lane_search import BoardPanel

NORMAL, LONG = (28, 10, 30), (1000, 4, 231)
MODES = [
    (16, 160, 1280, "pulses", NORMAL, 151, "frame"),
    (16, 160, 1280, "events", NORMAL, 151, "frame"),
    (16, 160, 1440, "burst", NORMAL, 151, "frame"),
    (16, 160, 1500, "burst", NORMAL, 151, "frame"),
    (16, 160, 1440, "burst", NORMAL, 16, "frame"),
    (16, 160, 1440, "burst", NORMAL, 571, "frame"),
    (16, 160, 1440, "burst", NORMAL, 1000, "frame"),
    (16, 160, 1440, "burst", LONG, 238, "frame"),
    (16, 120, 960, "pulses", NORMAL, 16, "frame"),
    (16, 120, 960, "pulses", NORMAL, 238, "frame"),
    (16, 80, 640, "pulses", NORMAL, 16, "frame"),
    (16, 80, 640, "pulses", NORMAL, 238, "frame"),
    (24, 120, 1440, "pulses", NORMAL, 16, "frame"),
    (24, 120, 1440, "pulses", NORMAL, 238, "frame"),
    (24, 80, 960, "pulses", NORMAL, 16, "frame"),
    (24, 80, 960, "pulses", NORMAL, 238, "frame"),
    (18, 160, 1440, "pulses", NORMAL, 16, "frame"),
    (18, 160, 1440, "pulses", NORMAL, 151, "frame"),
    (18, 120, 1080, "pulses", NORMAL, 238, "frame"),
    (16, 160, 1280, "pulses", NORMAL, 151, "ramp"),
    (18, 160, 1440, "pulses", NORMAL, 151, "ramp"),
    (24, 120, 1440, "pulses", NORMAL, 16, "ramp"),
]
FINE = [
    (16, 160, 1280, "pulses", NORMAL, 151, "frame"),
    (16, 160, 1280, "pulses", NORMAL, 400, "frame"),
    (16, 160, 1280, "pulses", NORMAL, 238, "frame"),
    (16, 160, 1280, "pulses", NORMAL, 571, "frame"),
    (16, 160, 1280, "pulses", NORMAL, 300, "frame"),
    (16, 160, 1280, "pulses", NORMAL, 151, "frame"),
    (18, 160, 1440, "pulses", NORMAL, 571, "frame"),
    (16, 160, 1280, "pulses", NORMAL, 571, "ramp"),
    (18, 160, 1440, "pulses", NORMAL, 571, "ramp"),
    (24, 120, 1440, "pulses", NORMAL, 238, "ramp"),
]
PICK = [
    (16, 160, 1280, "pulses", (28, 10, 30), 151, "frame"),
    (16, 160, 1280, "pulses", (28, 10, 30), 571, "frame"),
    (16, 160, 1280, "pulses", (360, 10, 30), 548, "frame"),
    (16, 160, 1280, "pulses", (808, 10, 30), 652, "frame"),
    (16, 120, 960, "pulses", (104, 10, 30), 280, "frame"),
    (16, 120, 960, "pulses", (296, 10, 30), 652, "frame"),
    (16, 80, 640, "pulses", (8, 10, 30), 185, "frame"),
    (18, 160, 1440, "pulses", (28, 10, 30), 151, "frame"),
    (18, 160, 1440, "pulses", (28, 10, 30), 571, "frame"),
    (18, 160, 1440, "pulses", (360, 10, 30), 548, "frame"),
    (18, 160, 1440, "pulses", (808, 10, 30), 652, "frame"),
    (18, 120, 1080, "pulses", (104, 10, 30), 280, "frame"),
    (18, 120, 1080, "pulses", (296, 10, 30), 652, "frame"),
    (18, 80, 720, "pulses", (8, 10, 30), 185, "frame"),
    (24, 120, 1440, "pulses", (104, 10, 30), 280, "frame"),
    (24, 120, 1440, "pulses", (296, 10, 30), 652, "frame"),
    (24, 80, 960, "pulses", (8, 10, 30), 185, "frame"),
]
FORMATS = {16: ("565", "55"), 18: ("666", "66"), 24: ("888", "77")}
FAULTS = {"s": "bright strip", "f": "flicker", "r": "rolls", "d": "diagonal",
          "t": "torn or shifted", "c": "wrong colours", "g": "visible colour steps",
          "x": "black"}


def touch(bench, on):
    bench.ask(f"i2cw addr=45 data={'0203' if on else '0201'}")


def show(bench, mode, with_touch=False):
    bits, clock, link, sync, (hfp, hsync, hbp), vfp, picture = mode
    name, colmod = FORMATS[bits]
    bench.open(link, "hs")
    bench.ask("power state=on")
    panel = BoardPanel(bench, link)
    panel.sending = 2
    bench.ask(f"setup reset=120 colmod={colmod}")
    panel.page(0)
    panel.write(6, 0x88, 0x10)
    bench.ask("dsiw speed=lp cmd=29")
    if with_touch:
        bench.ask("touchreset")
    else:
        touch(bench, False)
    reply = bench.ask(
        f"video mbps={link} clock={clock}000000 hfp={hfp} hsync={hsync} hbp={hbp} "
        f"vfp={vfp} mode={sync} format={name} pattern={picture}")
    bench.ask("light level=15")
    time.sleep(0.4)
    bench.ask("errors")
    return float(reply["hz"])


@contextmanager
def single_keys():
    stream = sys.stdin.fileno()
    saved = termios.tcgetattr(stream)
    try:
        tty.setcbreak(stream)
        yield
    finally:
        termios.tcsetattr(stream, termios.TCSAFLUSH, saved)


def judge(bench, title, with_touch=False):
    termios.tcflush(sys.stdin.fileno(), termios.TCIFLUSH)
    seen = []
    while True:
        print(f"\r\033[K{title}touch {'on ' if with_touch else 'off'} > {', '.join(seen)}", end="", flush=True)
        pressed = sys.stdin.read(1).lower()
        if pressed in ("q", "b", ""):
            print()
            return pressed or "q", with_touch
        if pressed == "p":
            with_touch = not with_touch
            touch(bench, with_touch)
            continue
        if pressed == "o" or (pressed in "\r\n " and seen):
            print("" if seen else "good")
            return seen, with_touch
        fault = FAULTS.get(pressed)
        if fault in seen:
            seen.remove(fault)
        elif fault:
            seen.append(fault)


def ask(bench, journal, modes, at, start_touch):
    while at < len(modes):
        mode = modes[at]
        bits, clock, link, sync, _, vfp, picture = mode
        print(f"\r\033[K{at + 1:2}/{len(modes)} changing picture ...", end="",
              flush=True)
        rate = show(bench, mode, start_touch)
        seen, with_touch = judge(bench, f"{at + 1:2}/{len(modes)} {rate:4.0f} Hz {bits} bit {clock} MHz "
                     f"{link} {sync:6} pause {vfp:4} {picture:5} ", start_touch)
        if seen == "q":
            break
        if seen == "b":
            at = max(at - 1, 0)
            continue
        journal.add("seen", number=at + 1, mode=mode, hz=rate, faults=seen, touch=with_touch,
                    errors=bench.ask("errors")["names"])
        at += 1


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default="/dev/cu.usbmodem2101")
    parser.add_argument("--start", type=int, default=1)
    parser.add_argument("--fine", action="store_true")
    parser.add_argument("--pick", action="store_true")
    parser.add_argument("--touch", action="store_true")
    args = parser.parse_args()
    name, modes = (("-pick", PICK) if args.pick else
                   ("-fine", FINE) if args.fine else ("", MODES))
    journal = Journal(RUNS / f"mode-check-10{name}.jsonl")
    board = Board(journal, args.port)
    bench = Bench(board)
    print("  ".join(f"{letter}={fault}" for letter, fault in FAULTS.items()))
    print("o=looks good  Enter=next after marking  same key again=unmark  p=touch on/off  b=back  q=stop\n")
    lit = False
    try:
        with single_keys():
            ask(bench, journal, modes, args.start - 1, args.touch)
        show(bench, MODES[0])
        lit = True
        print("60 Hz picture left on")
    finally:
        if not lit:
            board.ask(POWER_OFF)
            print("panel off")


if __name__ == "__main__":
    main()
