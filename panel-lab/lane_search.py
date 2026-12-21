import argparse
import json
import signal
import sys
import time

import reg_read
from bench import POWER_OFF, RUNS, BenchError, Board, Journal
from fast_test import Bench
from lane_finder import ARRIVED, CONFLICT, Finder, Stop, allowed

SOURCE = "lane search approved by the owner"
BATCH = 16
START = RUNS / "lane-search-start.json"


class BoardPanel:
    def __init__(self, bench, mbps):
        self.bench, self.mbps = bench, mbps
        self.sending = None

    def restart(self):
        self.bench.open(self.mbps, "stops")
        self.sending = 2
        self.bench.ask("power state=on")
        self.page(0)

    def off(self):
        self.bench.ask(POWER_OFF)
        self.sending = None

    def lanes(self, count):
        if count != self.sending:
            self.bench.ask("busclose")
            self.bench.ask(f"busopen lanes={count} mbps={self.mbps} clocklane=stops")
            self.sending = count

    def page(self, page):
        source = f" src={SOURCE}" if page else ""
        self.bench.ask(f"dsiw speed=lp cmd=ff data=5aa5{page:02x}{source}")

    def read(self, page, reg):
        self.page(page)
        reply = self.bench.reply(f"dsir speed=lp cmd={reg:02x} len=1")
        self.page(0)
        data = reply.get("data", "")
        return int(data, 16) if reply["result"] == "ok" and data else None

    def write(self, page, reg, value):
        self.page(page)
        self.bench.ask(f"dsiw speed=lp cmd={reg:02x} data={value:02x} src={SOURCE}")
        self.page(0)

    def command(self, speed, code):
        data = " data=00" if code == 0x35 else ""
        sent = self.bench.ask(f"dsiw speed={speed} cmd={code:02x}{data}")
        if sent.get("settled") != "1":
            raise BenchError(f"{speed} {code:02x} was not confirmed as sent")
        tear = self.bench.reply("dsir speed=lp cmd=0e len=1").get("data")
        return tear == ("80" if code == 0x35 else "00")

    def errors(self):
        return self.bench.ask("errors")["names"]

    def snapshot(self):
        self.restart()
        self.bench.ask("touchreset")
        self.bench.board.listen(0.3)

        def ask(line):
            reply, _ = self.bench.board.ask(line, keep=False)
            if reply["result"] != "ok":
                raise BenchError(f"{line}: {reply}")
            return reply.get("data", "")

        return {f"{page:02x}:{reg:02x}": reg_read.read_once(ask, page, reg)
                for page in range(reg_read.PAGES)
                for reg in range(reg_read.REGISTERS)}


def changed(before, after, unsteady):
    return [f"{key} {before[key]:02x}>{after[key]:02x}" for key in before
            if before[key] != after[key] and key not in unsteady]


def baseline(panel):
    if START.exists():
        saved = json.loads(START.read_text())
        return saved["values"], set(saved["unsteady"])
    first, second = panel.snapshot(), panel.snapshot()
    unsteady = {key for key in first if first[key] != second[key]}
    START.write_text(json.dumps({"values": first, "unsteady": sorted(unsteady)}))
    return first, unsteady


def control(panel, finder):
    print("errors seen with nothing changed:", finder.learn(20))
    panel.restart()
    slow = [panel.command("lp", 0x35) and panel.command("lp", 0x34)
            for _ in range(20)]
    print(f"a command that arrives is recognised {sum(slow)} of {len(slow)}")
    kinds = []
    for _ in range(20):
        panel.restart()
        kinds.append(finder.look()[0])
    print("look with nothing changed:", {kind: kinds.count(kind) for kind in kinds})
    start, unsteady = baseline(panel)
    print(f"{len(start)} registers saved, unsteady {sorted(unsteady)}")
    print("changed since then:", changed(start, panel.snapshot(), unsteady) or "none")


def search(panel, finder, page, seconds, journal):
    start, unsteady = baseline(panel)
    done_file = RUNS / f"lane-search-{page:02x}.json"
    done = json.loads(done_file.read_text()) if done_file.exists() else {}
    finder.learn(20)
    todo = [reg for reg in range(0x100)
            if allowed(page, reg) and f"{reg:02x}" not in done]
    end, found = time.monotonic() + seconds, []
    while todo and not found and time.monotonic() < end:
        batch, todo = todo[:BATCH], todo[BATCH:]
        passed = {}
        for reg in batch:
            kept, hits = finder.register(page, reg, start[f"{page:02x}:{reg:02x}"])
            passed[f"{reg:02x}"] = {"kept": kept, "hits": hits}
            for hit in hits:
                journal.add("hit", hit=hit)
                mark = ("skipped" if hit[3] == CONFLICT
                        else "confirmed" if hit[-1] else "not repeated")
                print("HIT", mark,
                      f"{hit[0]:02x}:{hit[1]:02x}={hit[2]:02x}", *hit[3:6], flush=True)
            found += [hit for hit in hits if hit[-1] and hit[3] == ARRIVED]
            if found:
                break
        lasting = changed(start, panel.snapshot(), unsteady)
        if lasting:
            raise Stop(f"these registers did not go back: {lasting}")
        done |= passed
        done_file.write_text(json.dumps(done, indent=1) + "\n")
        writable = sum(one["kept"] != 0 for one in passed.values())
        print(f"page {page:02x}, {len(done)} registers done, {len(todo)} left, "
              f"{writable} of {len(passed)} writable, nothing lasting", flush=True)
    return bool(found)


def main():
    parser = argparse.ArgumentParser(description="Search for an unknown lane setting")
    parser.add_argument("part", choices=["control", "search"])
    parser.add_argument("--page", type=lambda text: int(text, 16), default=6)
    parser.add_argument("--mbps", type=int, default=500)
    parser.add_argument("--seconds", type=int, default=3600)
    parser.add_argument("--port", default="/dev/cu.usbmodem2101")
    args = parser.parse_args()
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    journal = Journal(RUNS / time.strftime("lane-search-%Y%m%d-%H%M%S.jsonl"))
    board = Board(journal, args.port)
    panel = BoardPanel(Bench(board), args.mbps)
    finder = Finder(panel, lambda **fields: journal.add("attempt", **fields))
    code = 0
    try:
        if args.part == "control":
            control(panel, finder)
        else:
            code = 3 if search(panel, finder, args.page, args.seconds, journal) else 0
    except (Stop, BenchError, reg_read.ReadError) as error:
        code = 2
        print(f"STOPPED {error}", file=sys.stderr)
    finally:
        print("panel off", board.ask(POWER_OFF)[0]["result"])
    return code


if __name__ == "__main__":
    sys.exit(main())
