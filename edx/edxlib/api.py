import os
import re
from pathlib import Path

from . import media
from .player import Player, play, validate_condition
from .service import Client, Error, Target


class Condition(dict):
    def __init__(self, **checks):
        super().__init__(checks)
        try:
            validate_condition(self)
        except re.error as exc:
            raise Error(f"Invalid condition. {exc}") from exc


class Device:
    def __init__(self, client):
        self.client = client
        self.player = Player(client)

    def status(self):
        return media.status(self.client)

    def text(self):
        return self.client.screen_text(None)

    def screenshot(self, path):
        return self.client.screenshot(Path(path))

    def keys(self, codes, timeout=20):
        self._step({"do": [{"keys": codes}], "timeout": timeout})

    def type(self, text, layout, timeout=20):
        self._step({"do": [{"type": text}], "timeout": timeout}, layout=layout)

    def mouse(self, dx=0, dy=0, wheel=0, buttons=0):
        self._step({"do": [{"mouse": [dx, dy, wheel, buttons]}]})

    def press(self, codes, hold=0, repeat=1, interval=0, timeout=20):
        self._step({"do": [{"press": codes, "hold": hold, "repeat": repeat, "interval": interval}], "timeout": timeout})

    def click(self, button=1, hold=0, repeat=1, interval=0, timeout=20):
        self._step({"do": [{"click": button, "hold": hold, "repeat": repeat, "interval": interval}], "timeout": timeout})

    def move(self, dx, dy, over=0, timeout=20):
        self._step({"do": [{"move": [dx, dy], "over": over}], "timeout": timeout})

    def to(self, x, y, over=0, timeout=20):
        self._step({"do": [{"to": [x, y], "over": over}], "timeout": timeout})

    def drag(self, button=1, move=None, to=None, over=0, timeout=20):
        target = {name: value for name, value in (("move", move), ("to", to)) if value is not None}
        self._step({"do": [{"drag": button, **target, "over": over}], "timeout": timeout})

    def wait(self, condition, timeout=20, settle=2):
        self._step({"wait": "condition", "timeout": timeout, "settle": settle},
                   conditions={"condition": condition})

    def answer(self, answers, until, timeout=20, settle=2):
        conditions = {"until": until, **{str(index): when for index, (when, _) in enumerate(answers)}}
        self._step({"wait": "until", "timeout": timeout, "settle": settle,
                    "answers": [{"when": str(index), "do": do if isinstance(do, list) else [do]}
                                for index, (_, do) in enumerate(answers)]}, conditions=conditions)

    def floppy(self, path=None, read_write=False, fork=False):
        mount = path and media.Mount(media.Remote.storage(path), read_write, fork)
        return media.change_floppy(self.client, mount or None)

    def cdrom(self, path=None):
        return media.mount(self.client, media.Remote.disc(path).path if path else "")

    def upload(self, local, remote):
        local = Path(local)
        return media.store(self.client, local, media.transfer_path("storage", remote, None, local))

    def create_disk(self, name, mib, fat=False):
        return media.create(self.client, name, mib, fat)

    def select_disk(self, name):
        return self.client.select(media.image_name(name))

    def reset(self):
        return self.client.reset()

    def play(self, path):
        return play(self.player, Path(path))

    def _step(self, step, **root):
        return self.player.play({**root, "steps": [step]}, hold=True)


def connect(target=None):
    return Device(Client(Target.parse(target or os.environ.get("EDX_TARGET"))))
