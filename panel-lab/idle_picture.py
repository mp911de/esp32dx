import argparse
import statistics
import sys
import time

sys.path.insert(0, "../light-eye")
import eye

from bench import POWER_OFF, RUNS, BenchError, Board, Journal
from fast_test import Bench

SOURCE = "ILI9881C V102 p. 145, 152 and 272, idle mode picture"
WIDTH, HEIGHT, PIXELS = 1200, 1920, 20
COLORS = {"white": "ffffff", "black": "000000"}


def lux(journal, label):
    readings, faults = eye.record(eye.find_port(), 2)
    if not readings:
        raise BenchError(f"light sensor silent: {faults}")
    value = statistics.median(one["lux"] for _, one in readings)
    journal.add("lux", label=label, lux=value)
    print(f"{value:8.2f} lux  {label}", flush=True)


def fill(bench, color, rows):
    data = COLORS[color] * PIXELS
    started = time.monotonic()
    for at in range(rows * WIDTH // PIXELS):
        command = "3c" if at else "2c"
        reply, _ = bench.board.ask(
            f"dsiw speed=lp cmd={command} data={data} src={SOURCE}", keep=at < 2)
        if reply["result"] != "ok":
            raise BenchError(f"packet {at}: {reply}")
    print(f"{rows} rows {color} sent in {time.monotonic() - started:.1f} s", flush=True)


def state(bench):
    mode = bench.reply("dsir speed=lp cmd=0a len=1").get("data")
    names = bench.ask("errors")["names"]
    print(f"          0a reads {mode}, errors {names}", flush=True)


def main():
    parser = argparse.ArgumentParser(description="Show a picture from panel memory")
    parser.add_argument("--rows", type=int, default=HEIGHT)
    parser.add_argument("--port", default="/dev/cu.usbmodem2101")
    args = parser.parse_args()
    journal = Journal(RUNS / time.strftime("idle-%Y%m%d-%H%M%S.jsonl"))
    board = Board(journal, args.port)
    bench = Bench(board)
    code = 0
    try:
        bench.open(500, "stops")
        bench.ask("power state=on")
        bench.ask("setup reset=120 colmod=none")
        bench.ask("dsiw speed=lp cmd=29")
        lux(journal, "backlight off")
        bench.ask("light level=15")
        lux(journal, "display on, idle off")
        state(bench)
        for code_, label in (("39", "idle on, memory as it started"),
                             ("23", "idle on, all pixels on"),
                             ("22", "idle on, all pixels off"),
                             ("13", "idle on, normal")):
            bench.ask(f"dsiw speed=lp cmd={code_}")
            time.sleep(0.3)
            lux(journal, label)
            state(bench)
        for color in COLORS:
            fill(bench, color, args.rows)
            lux(journal, f"idle on, {color} written")
            state(bench)
        bench.ask("dsiw speed=lp cmd=38")
        lux(journal, "idle off again")
        state(bench)
    except BenchError as error:
        code = 2
        print(f"STOPPED {error}", file=sys.stderr)
    finally:
        print("panel off", board.ask(POWER_OFF)[0]["result"])
    return code


if __name__ == "__main__":
    sys.exit(main())
