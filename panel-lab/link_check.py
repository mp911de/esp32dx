INVALID = "INVALID"
RECEIVES = "RECEIVES"
REJECTS = "REJECTS"
TRIES = 3
NOTHING = "nothing, the panel takes no fast packets"


def tear(ask):
    return ask("dsir speed=lp cmd=0e len=1").get("data")


def arrives(ask, speed):
    ask("dsiw speed=lp cmd=35 data=00")
    before = tear(ask)
    sent = ask(f"dsiw speed={speed} cmd=34")
    after = tear(ask)
    valid = before == "80" and sent.get("settled") == "1" and after in ("80", "00")
    return valid, after == "00"


def check_link(ask):
    ask("errors")
    idle = ask("errors").get("names")
    if idle != "none":
        return INVALID, f"errors with nothing sent: {idle}"
    slow = [arrives(ask, "lp") for _ in range(TRIES)]
    if slow != [(True, True)] * TRIES:
        return INVALID, "the slow control command did not arrive"
    ask("errors")
    fast = [arrives(ask, "hs") for _ in range(TRIES)]
    names = ask("errors").get("names")
    ask("dsiw speed=lp cmd=35 data=00")
    if not all(valid for valid, _ in fast):
        return INVALID, "the fast packet was not confirmed as sent"
    hits = sum(hit for _, hit in fast)
    detail = f"fast {hits}/{TRIES}, panel reports {names}"
    good = hits == TRIES and names == "none"
    return (RECEIVES if good else REJECTS), detail


def allowed_claim(verdict, claim):
    return claim if verdict == RECEIVES else NOTHING


def hdmi_cause(untouched, off, restored, read_back):
    every = untouched + off + restored
    if INVALID in every or not every:
        return "nothing, a control failed"
    if not read_back:
        return "nothing, the read-back does not show the receiver off"
    if RECEIVES not in every:
        return "switching the receiver off did not fix it at these rates"
    if RECEIVES in off and RECEIVES not in untouched + restored:
        return "the HDMI chip blocks fast packets in its untouched state"
    return "fast packets also arrive with the HDMI receiver on"
