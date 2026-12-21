import sys

from link_check import (
    INVALID,
    NOTHING,
    RECEIVES,
    REJECTS,
    allowed_claim,
    check_link,
    hdmi_cause,
)


class Panel:
    def __init__(self, fast=True, slow=True, settled=True, noise="none"):
        self.fast, self.slow, self.settled = fast, slow, settled
        self.noise, self.errors, self.tear = noise, "none", "00"

    def ask(self, line):
        if line == "errors":
            names, self.errors = self.errors, self.noise
            return {"names": names}
        if line.startswith("dsir"):
            return {"data": self.tear}
        fast = "speed=hs" in line
        if fast and not self.fast:
            self.errors = "panel:start-sync"
        elif fast or self.slow:
            self.tear = "80" if "cmd=35" in line else "00"
        return {"settled": "1"} if self.settled else {}


CASES = (
    ("good link", Panel(), RECEIVES),
    ("panel refuses fast packets", Panel(fast=False), REJECTS),
    ("2026-12-20 lane test, speed changed back too early",
     Panel(settled=False), INVALID),
    ("slow control fails", Panel(slow=False), INVALID),
    ("errors with nothing sent", Panel(noise="panel:ecc"), INVALID),
)

failed = 0
for name, panel, expected in CASES:
    got, detail = check_link(panel.ask)
    claim = allowed_claim(got, "this video mode")
    good = got == expected and (claim == NOTHING) == (expected != RECEIVES)
    failed += not good
    print(f"{'ok  ' if good else 'FAIL'} {name} -> {got}, {detail}")
CAUSES = (
    ("only with the receiver off", REJECTS, RECEIVES, REJECTS, True, "blocks"),
    ("never", REJECTS, REJECTS, REJECTS, True, "did not fix"),
    ("never, receiver still on", REJECTS, REJECTS, REJECTS, False, "nothing"),
    ("always", RECEIVES, RECEIVES, RECEIVES, True, "also arrive"),
    ("a control failed", REJECTS, INVALID, REJECTS, True, "nothing"),
)
for name, untouched, off, restored, read_back, expected in CAUSES:
    got = hdmi_cause([untouched], [off], [restored], read_back)
    good = expected in got
    failed += not good
    print(f"{'ok  ' if good else 'FAIL'} HDMI chip, arrives {name} -> {got}")
print(f"{failed} failed")
sys.exit(failed != 0)
