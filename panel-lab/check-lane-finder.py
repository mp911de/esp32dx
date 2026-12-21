import sys

from lane_finder import ARRIVED, CONFLICT, NEVER, NEW, SAME, Finder, Stop

BOTH = "panel:start-of-transmission,panel:start-sync"


class Fake:
    def __init__(self, switch=None, kind=ARRIVED, flaky=False, lasting=None,
                 deaf=None):
        self.switch, self.kind, self.flaky = switch, kind, flaky
        self.lasting, self.deaf = lasting, deaf
        self.start = {(page, reg): reg * 7 + page & 0xFF
                      for page in range(32) for reg in range(256)}
        self.now, self.tear, self.error = dict(self.start), False, "none"
        self.count, self.hits, self.writes, self.offs = 0, 0, [], 0

    def restart(self):
        self.now, self.count = dict(self.start), self.count + 1

    def off(self):
        self.restart()
        self.offs += 1

    def lanes(self, count):
        self.sending = count

    def read(self, page, reg):
        return self.now[page, reg]

    def write(self, page, reg, value):
        self.writes.append((page, reg))
        self.now[page, reg] = value
        if self.lasting == (page, reg):
            self.start[page, reg] = value

    def switched(self):
        if self.switch is None:
            return False
        page, reg, mask = self.switch
        on = (self.now[page, reg] ^ self.start[page, reg]) == mask
        self.hits += on
        return on and not (self.flaky and self.hits > 1)

    def command(self, speed, code):
        if speed == "lp":
            page, reg = self.deaf or (0, 0)
            return not (self.deaf and self.now[page, reg] != self.start[page, reg])
        if self.sending == 2 and self.switched():
            self.error = {ARRIVED: "none", CONFLICT: "p4:contention-high",
                          "FALSE": "p4:low-power-sync"}.get(self.kind, "panel:ecc")
            if self.kind == "FALSE":
                return True
            return self.kind == ARRIVED
        self.error = BOTH if self.count % 3 else "panel:start-sync"
        return False

    def errors(self):
        names, self.error = self.error, "none"
        return names


def search(panel, registers=range(0x40, 0x50), page=6):
    finder, found = Finder(panel), []
    finder.learn(6)
    for reg in registers:
        found += finder.register(page, reg, panel.start[page, reg])[1]
    return found


def usual_states(panel):
    finder = Finder(panel)
    finder.learn(6)
    seen = set()
    for _ in range(6):
        panel.restart()
        seen.add(finder.look()[0])
    return seen == {SAME}


def stops(work):
    try:
        work()
    except Stop:
        return True
    return False


def main():
    two_bits = search(Fake((6, 0x4B, 0x12)))
    one_bit = search(Fake((6, 0x47, 0x02)))
    near = search(Fake((6, 0x47, 0x02), kind=NEW))
    flaky = search(Fake((6, 0x47, 0x02), flaky=True))
    fight = Fake((6, 0x47, 0x02), kind=CONFLICT)
    fights = search(fight)
    false = search(Fake((6, 0x47, 0x02), kind="FALSE"))
    deaf = Fake((6, 0x4C, 0x01), deaf=(6, 0x45))
    quiet = Fake()
    checks = {
        "finds a hidden two bit lane switch": len(two_bits) == 1
        and two_bits[0][1] == 0x4B and two_bits[0][3] == ARRIVED and two_bits[0][6],
        "finds a hidden one bit lane switch": len(one_bit) == 1
        and one_bit[0][1] == 0x47 and one_bit[0][6],
        "reports a new kind of error as progress": bool(near)
        and all(one[3] == NEW and one[6] for one in near),
        "does not confirm a hit that happens once": len(flaky) == 1
        and not flaky[0][6],
        "switches off and skips a register on a wire conflict":
            [one[3] for one in fights] == [CONFLICT] and fight.offs == 1
            and fight.writes.count((6, 0x47)) == 2,
        "an answer with P4 errors is no arrival":
            ARRIVED not in [one[3] for one in false],
        "reports nothing on a panel without a switch": search(quiet) == [],
        "the two usual error states are not progress": usual_states(Fake()),
        "goes on after a value that stops the slow commands":
            [one[1] for one in search(deaf) if one[6]] == [0x4C],
        "stops when a change survives a reset": stops(
            lambda: search(Fake(lasting=(6, 0x44)))),
        "never writes a forbidden register": all(
            stops(lambda p=page, r=reg: Finder(Fake()).attempt(p, r, 0, 1))
            for page, reg in NEVER),
    }
    for name, passed in checks.items():
        print("ok  " if passed else "FAIL", name)
    return 0 if all(checks.values()) else 1


if __name__ == "__main__":
    sys.exit(main())
