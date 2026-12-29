import json
import math
import re
import time
from dataclasses import dataclass
from pathlib import Path

from . import media
from .input import Input
from .service import Error, remaining

ROWS = (("1234567890", 2), ("qwertyuiop", 16), ("asdfghjkl", 30), ("zxcvbnm", 44))
GERMAN = {"y": 44, "z": 21, "\\": 524, ":": 308, "-": 53, "/": 264, "=": 267,
          ">": 342, "<": 86, "_": 309, "?": 268, "*": 283, "+": 27, ";": 307, "$": 261,
          "!": 258, '"': 259, "%": 262, "&": 263, "(": 265, ")": 266, "'": 299, "#": 43}
US = {"\\": 43, ":": 295, "-": 12, "/": 53, "=": 13, ">": 308, "<": 307, "_": 268, "?": 309,
      "*": 265, "+": 269, ";": 39, "$": 261, "!": 258, '"': 296, "%": 262, "&": 264,
      "(": 266, ")": 267, "'": 40, "#": 260}
STEPS_PER_MESSAGE = 64
LIMITS = {"hold": (0, 60000), "repeat": (1, 1000), "interval": (0, 60000), "over": (0, 60000)}
GESTURES = {"drag": {"move", "to", "over"}, "press": {"hold", "repeat", "interval"},
            "click": {"hold", "repeat", "interval"}, "move": {"over"}, "to": {"over"}}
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


def device_action(kind, value, base):
    if kind == "reset":
        require(value is True, "Use \"reset\": true.")
        return lambda client: client.reset()
    if kind == "upload":
        require(isinstance(value, list) and len(value) == 2 and all(isinstance(n, str) and n for n in value),
                "Upload expects [local file, SD path].")
        local = base / value[0]
        require(local.is_file(), f"Expected a regular file at {local}.")
        remote = media.transfer_path("storage", value[1], None, local)
        return lambda client: media.store(client, local, remote)
    require(value is None or isinstance(value, str) and value, f"Use an SD path or null for {kind}.")
    if kind == "cdrom":
        path = media.Remote.disc(value).path if value else ""
        require(path != "/discs", "Specify an ISO or folder inside /discs.")
        return lambda client: media.mount(client, path)
    mount = media.Mount(media.Remote.storage(value)) if value else None
    require(mount is None or mount.source.path != "/", "Specify an SD file or folder below the root.")
    return lambda client: media.change_floppy(client, mount)


def gesture(kind, item):
    require(set(item) <= {kind, *GESTURES[kind]}, f"Invalid {kind} properties.")
    for name in item.keys() & LIMITS.keys():
        low, high = LIMITS[name]
        require(vector([item[name]], 1, low, high), f"Use {low}..{high} for {name}.")
    if kind == "press":
        codes = item["press"]
        require(isinstance(codes, list) and vector(codes, len(codes), 1, 255) and 1 <= len(codes) <= 16,
                "Press expects a list of 1..16 key codes from 1 to 255.")
    if "move" in item:
        require(vector(item["move"], 2, -32768, 32767), "Move expects [dx, dy].")
    if "to" in item:
        require(vector(item["to"], 2, 0, 32767), "To expects [x, y] in the Guest picture.")
    if kind in ("press", "move", "to"):
        return [item]
    button = item[kind]
    require(vector([button], 1, 1, 7), f"Use a button mask of 1..7 for {kind}.")
    options = {name: value for name, value in item.items() if name != kind}
    if kind == "click":
        return [{"button": button, **options}]
    require(("move" in item) != ("to" in item), "Drag needs either move or to.")
    return [{"button": button, "state": "down"}, options, {"button": button, "state": "up"}]


def mouse_steps(dx, dy, wheel, buttons):
    steps = []
    if dx or dy:
        steps.append({"move": [dx, dy]})
    if wheel:
        steps.append({"wheel": wheel})
    if buttons != 7:
        steps.append({"button": 7 - buttons, "state": "up"})
    if buttons:
        steps.append({"button": buttons, "state": "down"})
    return steps


def action(item, layout, base=Path()):
    if callable(item):
        return [("call", lambda client: item())]
    require(isinstance(item, dict), "Expected an action object.")
    for kind in GESTURES:
        if kind in item:
            return [(kind, gesture(kind, item))]
    require(len(item) == 1, "Each action needs one key.")
    kind, value = next(iter(item.items()))
    if kind in ("floppy", "cdrom", "reset", "upload"):
        return [(kind, device_action(kind, value, base))]
    if kind == "mouse":
        require(vector(value, 4, -32768, 32767) and 0 <= value[3] <= 7,
                "Mouse expects [dx, dy, wheel, buttons].")
        return [("mouse", mouse_steps(*value))]
    require(kind in ("keys", "type") and isinstance(value, str) and value,
            "Use keys, type, press, mouse, click, move, to, drag, floppy, cdrom, reset or upload.")
    if kind == "type":
        codes = key_codes(value, layout)
    else:
        require(re.fullmatch(r"-?[0-9]{1,3}(,-?[0-9]{1,3})*", value), "Invalid key sequence.")
        codes = [int(n) for n in value.split(",")]
        require(all(1 <= abs(n) <= 255 for n in codes), "Key codes must be 1..255 or their negatives.")
    steps = [{"down" if code > 0 else "up": [abs(code)]} for code in codes]
    return [("keys", steps[i:i + STEPS_PER_MESSAGE]) for i in range(0, len(steps), STEPS_PER_MESSAGE)]


def rectangle(spot):
    require(isinstance(spot, dict) and set(spot) <= {"at", "area", "color", "tolerance"},
            "Invalid spot properties.")
    point = spot.get("at")
    area = spot.get("area", [5, 5])
    require(vector(point, 2, 0, 32767) and vector(area, 2, 1, 32767), "Invalid spot coordinates.")
    x, y = (p - n // 2 for p, n in zip(point, area))
    require(x >= 0 and y >= 0, "Spot outside the picture.")
    color = spot.get("color")
    require(isinstance(color, str) and re.fullmatch(r"#[a-fA-F0-9]{6}", color), "Expected #RRGGBB.")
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


@dataclass
class Step:
    index: int
    name: str
    events: list
    wait: str
    timeout: float
    settle: int
    answers: list

    def __str__(self):
        text = f"Step {self.index}"
        if self.name:
            text += f" \"{self.name}\""
        if self.wait:
            text += f" waiting for {self.wait}"
        return text


def validate(document, base=Path()):
    require(isinstance(document, dict) and set(document) <= {"layout", "conditions", "steps"},
            "Expected a script with conditions and steps.")
    layout = document.get("layout")
    require(layout in (None, "us", "de"), "Unknown keyboard layout.")
    conditions = document.get("conditions", {})
    steps = document.get("steps")
    require(isinstance(conditions, dict) and isinstance(steps, list) and steps, "Expected a nonempty steps array.")
    for condition in conditions.values():
        validate_condition(condition)

    def events(actions):
        require(isinstance(actions, list), "Expected a list of actions.")
        return [event for item in actions for event in action(item, layout, base)]

    result = []
    for index, step in enumerate(steps, 1):
        require(isinstance(step, dict) and set(step) <= {"name", "do", "wait", "answers", "timeout", "settle"},
                "Invalid step.")
        name = step.get("name", "")
        actions = step.get("do", [])
        wait = step.get("wait")
        answers = step.get("answers", [])
        require(isinstance(name, str), "Expected a step name.")
        require(isinstance(actions, list) and (actions or wait), "Expected actions or a wait.")
        require(wait is None or isinstance(wait, str) and wait in conditions, f"Unknown condition {wait!r}.")
        require(isinstance(answers, list) and (wait or not answers), "Answers need a wait.")
        for answer in answers:
            require(isinstance(answer, dict) and set(answer) == {"when", "do"} and answer["do"],
                    "Each answer needs when and do.")
            require(isinstance(answer["when"], str) and answer["when"] in conditions,
                    f"Unknown condition {answer['when']!r}.")
        timeout, settle = step.get("timeout", 20), step.get("settle", 2)
        require(type(timeout) in (float, int) and 0 < timeout <= 86400 and math.isfinite(timeout),
                "Use a timeout in seconds up to 86400.")
        require(type(settle) is int and settle > 0, "Expected a positive settle count.")
        result.append(Step(index, name, events(actions), wait, timeout, settle,
                           [(answer["when"], events(answer["do"])) for answer in answers]))
    return result


class Frame:
    def __init__(self, client):
        self.client = client
        self.seen = {}

    def status(self, deadline):
        if "status" not in self.seen:
            self.seen["status"] = self.client.status(deadline)
        return self.seen["status"]

    def screen_text(self, deadline):
        if "text" not in self.seen:
            self.seen["text"] = self.client.screen_text(deadline)
        return self.seen["text"]

    def probe(self, rectangles, deadline):
        return self.client.probe(rectangles, deadline)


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
            color = bytes.fromhex(expected["color"][1:])
            if not vector(actual, 3, 0, 255) or max(abs(a - b) for a, b in zip(color, actual)) > expected.get("tolerance", 16):
                return False
    return True


def observe(frame, condition, deadline):
    try:
        return sample(frame, condition, deadline)
    except Error as exc:
        if exc.code != 4:
            raise
        return {"error": str(exc)}


class Player:
    def __init__(self, client):
        self.client = client
        self.connection = None
        self.held = set()
        self.started = self.attempted = self.observed = None

    def release(self):
        connection, self.connection = self.connection, None
        self.held.clear()
        connection.close()

    def track(self, steps):
        for step in steps:
            self.held.update(step.get("down", ()))
            self.held.difference_update(step.get("up", ()), step.get("press", ()))

    def check(self, deadline):
        remaining(deadline)
        if self.connection:
            self.connection.check(deadline)

    def uptime(self):
        value = self.client.status(time.monotonic() + 3).get("uptime_ms")
        return value if type(value) is int else None

    def restarted(self):
        try:
            now = self.uptime()
        except Error:
            return False
        return self.started is not None and now is not None and now < self.started

    def perform(self, events, timeout, deadline):
        for kind, payload in events:
            if callable(payload):
                self.attempted = kind
                if self.connection and not self.held:
                    self.release()
                payload(self.client)
                deadline = time.monotonic() + timeout
            else:
                self.attempted = {kind: payload}
                if self.connection:
                    self.check(deadline)
                else:
                    self.connection = Input(self.client.target, deadline)
                self.connection.run(payload, deadline)
                self.track(payload)
        return deadline

    def step(self, conditions, step):
        self.attempted = None
        self.observed = {}
        deadline = self.perform(step.events, step.timeout, time.monotonic() + step.timeout)
        remaining(deadline)
        if step.wait is None:
            return
        condition = conditions[step.wait]
        consecutive = 0
        candidate = None
        stable = 0
        answered = {}
        while True:
            self.check(deadline)
            frame = Frame(self.client)
            self.observed = observe(frame, condition, deadline)
            remaining(deadline)
            consecutive = consecutive + 1 if matches(condition, self.observed) else 0
            if consecutive >= step.settle:
                return
            match = None
            if not consecutive:
                for index, (when, events) in enumerate(step.answers):
                    values = observe(frame, conditions[when], deadline)
                    if matches(conditions[when], values):
                        match = index
                        break
            stable = stable + 1 if match is not None and match == candidate else int(match is not None)
            candidate = match
            if match is not None and answered.get(match) == values:
                stable = 0
            elif stable >= step.settle:
                answered[match] = values
                stable = 0
                deadline = self.perform(events, step.timeout, deadline)
                continue
            time.sleep(min(0.25, remaining(deadline)))

    def play(self, document, base=Path(), hold=False):
        outer = self.started, self.attempted, self.observed
        failure = step = None
        holding = False
        self.started = None
        try:
            steps = validate(document, base)
            self.started = self.uptime()
            for step in steps:
                if step.name and self.client.notice:
                    self.client.notice(str(step))
                self.step(document.get("conditions", {}), step)
            self.check(None)
            if self.restarted():
                raise Error("The Device restarted during the script.", 4)
            holding = hold and bool(self.held)
        except Error as exc:
            failure = exc
            if step and "step" not in exc.details:
                if exc.code != 4 and self.restarted():
                    exc.args = (f"The Device restarted during the script. {exc}",)
                exc.details.update(step=step.index, name=step.name, attempted=self.attempted,
                                   expected=step.wait, observed=self.observed)
                try:
                    screen = self.client.screen_text(time.monotonic() + 3)
                except Error:
                    screen = None
                screen = "\n" + screen.rstrip() if isinstance(screen, str) else ""
                exc.args = (f"{step}. {exc}{screen}",)
            raise
        finally:
            self.started, self.attempted, self.observed = outer
            if self.connection and not holding:
                try:
                    self.release()
                except Error as exc:
                    if failure is None:
                        raise Error(f"Input release unconfirmed. {exc}", exc.code) from exc
                    failure.details["release_error"] = str(exc)
                    failure.args = (f"{failure} Input release unconfirmed.",)
        return {"steps": len(steps)}


def play(player, path):
    try:
        return player.play(json.loads(path.read_text(encoding="utf-8")), path.parent)
    except (ValueError, re.error, OverflowError) as exc:
        raise Error(f"Invalid script. {exc}") from exc
