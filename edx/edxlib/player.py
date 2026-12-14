import json
import math
import re
import time

from .service import Error, remaining

ROWS = (("1234567890", 2), ("qwertyuiop", 16), ("asdfghjkl", 30), ("zxcvbnm", 44))
GERMAN = {"y": 44, "z": 21, "\\": 524, ":": 308, "-": 53, "/": 264, "=": 267,
          ">": 342, "<": 86, "_": 309, "?": 268, "*": 283, "+": 27, ";": 307, "$": 261,
          "!": 258, '"': 259, "%": 262, "&": 263, "(": 265, ")": 266, "'": 299, "#": 43}
US = {"\\": 43, ":": 295, "-": 12, "/": 53, "=": 13, ">": 308, "<": 307, "_": 268, "?": 309,
      "*": 265, "+": 269, ";": 39, "$": 261, "!": 258, '"': 296, "%": 262, "&": 264,
      "(": 266, ")": 267, "'": 40, "#": 260}
KEYS_PER_REQUEST = 64
PLAIN = {"\r": 28, "\n": 28, " ": 57, ".": 52, ",": 51}


def require(valid, message):
    if not valid:
        raise Error(message)


def key_codes(text, layout):
    require(layout in ("de", "us"), "Typing needs a script layout of de or us.")
    table = {char: start + index for row, start in ROWS for index, char in enumerate(row)}
    table.update(PLAIN)
    table.update(GERMAN if layout == "de" else US)
    result = []
    for char in text:
        require(char.lower() in table and char.isascii(), f"No key types {char!r}.")
        code = table[char.lower()]
        key = code & 255
        modifier = 42 if code & 256 or char.isupper() else 100 if code & 512 else 0
        result.extend((modifier, key, -key, -modifier) if modifier else (key, -key))
    return result


def vector(values, size, low, high):
    return isinstance(values, list) and len(values) == size and all(
        type(n) is int and low <= n <= high for n in values)


def action(item, layout):
    require(isinstance(item, dict) and len(item) == 1, "Each action needs one key.")
    kind, value = next(iter(item.items()))
    if kind == "mouse":
        require(vector(value, 4, -32768, 32767) and 0 <= value[3] <= 7,
                "Mouse expects [dx, dy, wheel, buttons].")
        return [("mouse", dict(zip(("dx", "dy", "wheel", "buttons"), value)))]
    require(kind in ("keys", "type") and isinstance(value, str) and value, "Use keys, type or mouse.")
    if kind == "type":
        codes = key_codes(value, layout)
    else:
        require(re.fullmatch(r"-?[0-9]{1,3}(,-?[0-9]{1,3})*", value), "Invalid key sequence.")
        codes = [int(n) for n in value.split(",")]
        require(all(1 <= abs(n) <= 255 for n in codes), "Key codes must be 1..255 or their negatives.")
    return [("keys", {"codes": ",".join(map(str, codes[i:i + KEYS_PER_REQUEST]))})
            for i in range(0, len(codes), KEYS_PER_REQUEST)]


def rectangle(spot):
    require(isinstance(spot, dict) and set(spot) <= {"at", "area", "colour", "tolerance"},
            "Invalid spot properties.")
    point = spot.get("at")
    area = spot.get("area", [5, 5])
    require(vector(point, 2, 0, 32767) and vector(area, 2, 1, 32767), "Invalid spot coordinates.")
    x, y = (p - n // 2 for p, n in zip(point, area))
    require(x >= 0 and y >= 0, "Spot outside the picture.")
    colour = spot.get("colour")
    require(isinstance(colour, str) and re.fullmatch(r"#[a-fA-F0-9]{6}", colour), "Expected #RRGGBB.")
    require(vector([spot.get("tolerance", 16)], 1, 0, 255), "Invalid tolerance.")
    return [x, y, *area]


def validate_condition(condition):
    require(isinstance(condition, dict) and condition and
            set(condition) <= {"status", "text", "no_text", "picture", "spots"}, "Invalid condition.")
    if "status" in condition:
        status = condition["status"]
        require(isinstance(status, dict) and status and all(k and all(k.split(".")) for k in status),
                "Expected nonempty status properties.")
    for key in ("text", "no_text"):
        if key in condition:
            patterns = condition[key]
            require(isinstance(patterns, list) and patterns and all(isinstance(p, str) and p for p in patterns),
                    "Expected nonempty regular expressions.")
            for pattern in patterns:
                re.compile(pattern)
    if "picture" in condition:
        require(vector(condition["picture"], 2, 1, 32767), "Expected picture dimensions.")
    if "spots" in condition:
        spots = condition["spots"]
        require(isinstance(spots, list) and 1 <= len(spots) <= 16, "Use 1..16 spots per frame.")
        for spot in spots:
            x, y, w, h = rectangle(spot)
            if "picture" in condition:
                width, height = condition["picture"]
                require(x + w <= width and y + h <= height, "Spot outside the picture.")


def validate(document):
    require(isinstance(document, dict) and set(document) <= {"layout", "conditions", "steps"},
            "Expected a script with conditions and steps.")
    layout = document.get("layout")
    require(layout in (None, "us", "de"), "Unknown keyboard layout.")
    conditions = document.get("conditions", {})
    steps = document.get("steps")
    require(isinstance(conditions, dict) and isinstance(steps, list) and steps, "Expected a nonempty steps array.")
    for condition in conditions.values():
        validate_condition(condition)
    result = []
    for step in steps:
        require(isinstance(step, dict) and set(step) <= {"do", "wait", "timeout", "settle"}, "Invalid step.")
        actions = step.get("do", [])
        wait = step.get("wait")
        require(isinstance(actions, list) and (actions or wait), "Expected actions or a wait.")
        require(wait is None or isinstance(wait, str) and wait in conditions, f"Unknown condition {wait!r}.")
        timeout, settle = step.get("timeout", 20), step.get("settle", 2)
        require(type(timeout) in (float, int) and 0 < timeout <= 86400 and math.isfinite(timeout),
                "Use a timeout in seconds up to 86400.")
        require(type(settle) is int and settle > 0, "Expected a positive settle count.")
        result.append(([event for item in actions for event in action(item, layout)], wait, timeout, settle))
    return result


def sample(client, condition, deadline):
    values = {}
    if "status" in condition:
        status = client.status(deadline)
        values["status"] = {}
        for path in condition["status"]:
            value = status
            for key in path.split("."):
                if not isinstance(value, dict) or key not in value:
                    break
                value = value[key]
            else:
                values["status"][path] = value
    if "text" in condition or "no_text" in condition:
        values["text"] = client.screen_text(deadline)
    if "picture" in condition or "spots" in condition:
        probe = client.probe([rectangle(spot) for spot in condition.get("spots", [])], deadline)
        if "error" in probe:
            return probe
        values["picture"] = [probe["width"], probe["height"]]
        values["spots"] = probe["spots"]
    return values


def matches(condition, values):
    for field in ("status", "picture"):
        if field in condition and values.get(field) != condition[field]:
            return False
    for field in ("text", "no_text"):
        for pattern in condition.get(field, []):
            if "text" not in values or bool(re.search(pattern, values["text"], re.MULTILINE)) != (field == "text"):
                return False
    if "spots" in condition:
        spots = values.get("spots", [])
        if len(spots) != len(condition["spots"]):
            return False
        for expected, actual in zip(condition["spots"], spots):
            colour = bytes.fromhex(expected["colour"][1:])
            if not vector(actual, 3, 0, 255) or max(abs(a - b) for a, b in zip(colour, actual)) > expected.get("tolerance", 16):
                return False
    return True


class Player:
    def __init__(self, client):
        self.client = client
        self.owner = None

    def session(self, action, deadline=None):
        started = time.monotonic()
        result = self.client.session(action, self.owner, deadline)
        if action != "release":
            self.owner = result["owner"]
            self.renew_at = started + result["ttl_ms"] / 2000

    def check(self, deadline):
        remaining(deadline)
        if self.owner and time.monotonic() >= self.renew_at:
            self.session("renew", deadline)

    def step(self, conditions, events, wait, timeout, settle):
        deadline = time.monotonic() + timeout
        self.attempted = None
        self.observed = {}
        for kind, params in events:
            self.check(deadline)
            self.attempted = {kind: params}
            self.client.send_input(self.owner, kind, params, deadline)
        remaining(deadline)
        if wait is None:
            return
        condition = conditions[wait]
        consecutive = 0
        while consecutive < settle:
            self.check(deadline)
            try:
                self.observed = sample(self.client, condition, deadline)
            except Error as exc:
                if exc.code != 4:
                    raise
                self.observed = {"error": str(exc)}
            remaining(deadline)
            consecutive = consecutive + 1 if matches(condition, self.observed) else 0
            if consecutive < settle:
                time.sleep(min(0.25, remaining(deadline)))

    def play(self, document):
        steps = validate(document)
        if any(events for events, *_ in steps):
            self.session("acquire")
        failure = None
        try:
            for index, step in enumerate(steps, 1):
                self.step(document.get("conditions", {}), *step)
        except Error as exc:
            failure = exc
            exc.details.update(step=index, attempted=self.attempted, expected=step[1], observed=self.observed)
            exc.args = (f"Step {index}, wait {step[1]}. {exc}",)
            raise
        finally:
            if self.owner:
                try:
                    self.session("release", time.monotonic() + 3)
                except Error as exc:
                    if failure is None:
                        raise Error(f"Input release unconfirmed. {exc}", exc.code) from exc
                    failure.details["release_error"] = str(exc)
                    failure.args = (f"{failure} Input release unconfirmed.",)
                finally:
                    self.owner = None
        return {"steps": len(steps)}


def play(client, path):
    try:
        return Player(client).play(json.loads(path.read_text(encoding="utf-8")))
    except (ValueError, re.error, OverflowError) as exc:
        raise Error(f"Invalid script. {exc}") from exc
