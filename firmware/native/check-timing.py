#!/usr/bin/env python3
import json
import re
import sys
from pathlib import Path


def read_run(runs, mode):
    log = (runs / f"timing-{mode}.log").read_text()
    text = (runs / f"timing-{mode}.ppm.txt").read_text()
    rate = re.search(r"^Speed: \S+ (\d+) clocks per Guest second$", log, re.MULTILINE)
    waits = re.search(r"^Memory waits: read (\d+) write (\d+)$", log, re.MULTILINE)
    head = re.search(r"TIMING ticks (\d+) windows (\d+) divisor (\d+)", text)
    counts = {name: int(value) for name, value in re.findall(r"TIMING ([a-z-]+) (\d+)", text)}
    if not rate or not waits or not head or "TIMING done" not in text:
        raise SystemExit(f"FAIL timing {mode}: the probe did not finish")
    return int(rate.group(1)), tuple(map(int, waits.groups())), [int(value) for value in head.groups()], counts


def cost_of(row, waits, vram=0):
    read, write = waits
    return row["clocks"] + row.get("reads", 0) * read + row.get("writes", 0) * write + row.get("vram", 0) * vram


def main():
    native = Path(__file__).resolve().parent
    runs = Path(sys.argv[1])
    modes = sys.argv[2:]
    table = json.loads((native / "timing-expectations.json").read_text())
    pit = table["pit_hz"]
    tolerance = table["tolerance_percent"]
    failures = []
    measured = {}
    print(f"Source: {table['source']}")
    ports = table["ports"]
    print(f"Source: {ports['source']} Loop overhead: {ports['terms']}")
    for mode in modes:
        hz, waits, (ticks, windows, divisor), counts = read_run(runs, mode)
        vram = table["vram"]["wait"][mode]
        overhead = ports["overhead"] + waits[0]
        for operation, row in table["vram"]["ops"].items():
            name = f"vram-{operation}"
            clocks = (ticks * 65536 * hz / pit / counts[name] - overhead) / 8
            cost = cost_of(row, waits, vram)
            verdict = "ok  " if abs(clocks - cost) < 0.5 else "FAIL"
            print(f"{verdict} {mode:8} {name:17} {clocks:7.2f} clocks each, table {row['clocks']} + {row['vram']} x {vram} waits")
            if verdict == "FAIL":
                failures.append(f"{mode} {name}")
        for width, wait in ports["waits"][str(hz)].items():
            for operation, row in ports["dx"].items():
                base = cost_of(row, waits)
                name = f"{operation}-{width}"
                clocks = (ticks * 65536 * hz / pit / counts[name] - overhead) / 8
                verdict = "ok  " if abs(clocks - base - wait) < 0.5 else "FAIL"
                print(f"{verdict} {mode:8} {name:9} {clocks:7.2f} clocks each, table {base} + {wait} waits")
                if verdict == "FAIL":
                    failures.append(f"{mode} {name}")
        rows = [(loop, ticks * 65536 / pit, counts[loop["name"]]) for loop in table["loops"]]
        monkey = table["monkey"]
        rows.append((monkey, windows * divisor / pit, counts[monkey["name"]]))
        for loop, seconds, count in rows:
            clocks = seconds * hz / count
            cost = cost_of(loop, waits, vram)
            deviation = (clocks / cost - 1) * 100
            verdict = "ok  " if abs(deviation) <= tolerance else "FAIL"
            print(f"{verdict} {mode:8} {loop['name']:9} {count:9d} passes, {clocks:7.2f} clocks each, "
                  f"table {cost:3d} ({loop['terms']}), {deviation:+.2f} %")
            if verdict == "FAIL":
                failures.append(f"{mode} {loop['name']}")
            measured[(mode, loop["name"])] = (hz, count, cost)
        board = table["default_board"]
        if hz == board["clock_hz"]:
            fixed = (board["read_wait"], board["write_wait"])
            for loop, seconds, count in rows:
                if loop["name"] not in board["loops"]:
                    continue
                model = seconds * hz / cost_of(loop, fixed)
                deviation = (count / model - 1) * 100
                verdict = "ok  " if abs(deviation) <= tolerance else "FAIL"
                print(f"{verdict} {mode:8} board-{loop['name']:9} {count:9d} passes, model {model:.0f} for waits "
                      f"{fixed[0]}/{fixed[1]}, {deviation:+.2f} %")
                if verdict == "FAIL":
                    failures.append(f"{mode} board-{loop['name']}")
        window = divisor / pit
        monkey_cost = measured[(mode, "monkey")][2]
        expected = hz * window / monkey_cost
        least, most = counts["monkey-least"], counts["monkey-most"]
        for name, count in (("least", least), ("most", most)):
            deviation = (count / expected - 1) * 100
            verdict = "ok  " if abs(deviation) <= tolerance else "FAIL"
            print(f"{verdict} {mode:8} monkey-{name:5} {count:6d} passes in one {window * 1000:.3f} ms window, "
                  f"{count * monkey_cost / hz * 1e6:7.1f} us, table {expected:.1f}, {deviation:+.2f} %")
            if verdict == "FAIL":
                failures.append(f"{mode} monkey-{name}")
        print(f"     {mode:8} monkey    spread {most - least} passes over {windows} windows")
    names = [loop["name"] for loop in table["loops"]] + [table["monkey"]["name"]]
    for low in modes:
        for high in modes:
            hz_low, hz_high = measured[(low, names[0])][0], measured[(high, names[0])][0]
            if hz_high < 2 * hz_low * 0.97 or hz_high > 2 * hz_low * 1.5:
                continue
            for name in names:
                _, high_count, high_cost = measured[(high, name)]
                _, low_count, low_cost = measured[(low, name)]
                ratio = high_count * high_cost / (low_count * low_cost)
                deviation = (ratio / (hz_high / hz_low) - 1) * 100
                verdict = "ok  " if abs(deviation) <= table["doubling_tolerance_percent"] else "FAIL"
                print(f"{verdict} {high} against {low} {name:9} work clocks x{ratio:.4f}, clocks x{hz_high / hz_low:.4f}, "
                      f"{deviation:+.2f} %")
                if verdict == "FAIL":
                    failures.append(f"{high}/{low} {name}")
    if failures:
        raise SystemExit("FAIL timing: " + ", ".join(failures))


if __name__ == "__main__":
    main()
