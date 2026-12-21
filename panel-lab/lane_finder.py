from itertools import combinations

ARRIVED, NEW, SAME, LOST = "ARRIVED", "NEW", "SAME", "LOST"
CONFLICT = "CONFLICT"
REPEATS = 5
TESTED = {(0x06, 0x3E), (0x06, 0xD9), (0x06, 0xDD)}
NEVER = {(0x01, reg) for reg in range(0xE0, 0xE6)} | {
    (0x04, 0x6E), (0x04, 0x6F), (0x04, 0x8B), (0x04, 0xD7), (0x06, 0x13), (0x06, 0x65)}
PAGE_SWITCH = 0xFF
PAGE_NUMBER = 0xFE


class Stop(Exception):
    pass


def allowed(page, reg):
    return (page, reg) not in NEVER | TESTED and reg < PAGE_NUMBER


def masks(kept):
    bits = [bit for bit in range(8) if kept >> bit & 1]
    return [1 << low | 1 << high for low, high in combinations(bits, 2)]


class Finder:
    def __init__(self, panel, note=lambda **fields: None):
        self.panel, self.note = panel, note
        self.normal = {1: set(), 2: set()}

    def look(self):
        results = []
        for lanes in (2, 1):
            self.panel.lanes(lanes)
            if not self.panel.command("lp", 0x35):
                return LOST, lanes, "no slow command"
            names = self.panel.errors()
            if "contention" in names:
                return CONFLICT, lanes, names
            arrived = self.panel.command("hs", 0x34)
            names = self.panel.errors()
            if "contention" in names:
                return CONFLICT, lanes, names
            arrived = arrived and "p4:" not in names
            kind = (ARRIVED if arrived
                    else SAME if names in self.normal[lanes] else NEW)
            results.append((kind, lanes, names))
        return min(results, key=lambda one: (ARRIVED, NEW, SAME).index(one[0]))

    def learn(self, rounds):
        for _ in range(rounds):
            self.panel.restart()
            for lanes in (2, 1):
                self.panel.lanes(lanes)
                if not self.panel.command("lp", 0x35):
                    raise Stop("the slow control command does not arrive")
                self.panel.errors()
                if self.panel.command("hs", 0x34):
                    raise Stop("fast commands arrive with nothing changed")
                self.normal[lanes].add(self.panel.errors())
        return self.normal

    def attempt(self, page, reg, start, value):
        if not allowed(page, reg):
            raise Stop(f"{page:02x}:{reg:02x} is never written")
        self.panel.restart()
        before = self.panel.read(page, reg)
        if before != start:
            raise Stop(f"{page:02x}:{reg:02x} starts at {before:02x}, "
                       f"not {start:02x}, after a reset")
        self.panel.write(page, reg, value)
        back = self.panel.read(page, reg)
        seen = self.look()
        if seen[0] == CONFLICT:
            self.panel.off()
        return back, seen

    def confirm(self, page, reg, start, value, kind):
        for _ in range(REPEATS):
            if self.attempt(page, reg, start, value)[1][0] != kind:
                return False
            self.panel.restart()
            if self.look()[0] != SAME:
                return False
        return True

    def register(self, page, reg, start):
        kept, found = 0, []
        queue = [1 << bit for bit in range(8)]
        for step in range(2):
            for mask in queue:
                value = start ^ mask
                back, (kind, lanes, detail) = self.attempt(page, reg, start, value)
                if back is not None:
                    kept |= (back ^ start) & mask
                self.note(page=page, reg=reg, value=value, back=back,
                          outcome=kind, lanes=lanes, detail=detail)
                if kind == CONFLICT:
                    found.append((page, reg, value, kind, lanes, detail, False))
                    return kept, found
                if kind in (ARRIVED, NEW):
                    real = self.confirm(page, reg, start, value, kind)
                    found.append((page, reg, value, kind, lanes, detail, real))
                    if real and kind == ARRIVED:
                        return kept, found
            queue = masks(kept) if step == 0 else []
        return kept, found
