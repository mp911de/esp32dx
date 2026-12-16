import argparse
import json
import re
import signal
import subprocess
import sys
import time
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.dont_write_bytecode = True
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "native")]
import mac_process
import target

RATE = 44100
FILES = 10
PAUSE_MS = 15
SETTLE_SECONDS = 3
ENDED = re.compile(r"Sound recording (ended|failed)\D*(\d+) frames written, (\d+) lost, longest pause between blocks (\d+) us, "
                   r"slowest card write (\d+) us")


def captures(service):
    listed = json.loads(service.request("files?path=/audio-capture"))
    return sorted(entry["name"] for entry in listed["entries"] if re.fullmatch(r"capture-\d{6}\.wav", entry["name"]))


def join(service, names, folder):
    lengths = []
    with wave.open(str(folder / "joined.wav"), "wb") as out:
        out.setparams((2, 2, RATE, 0, "NONE", "not compressed"))
        for name in names:
            path = folder / name
            path.write_bytes(service.request("files/content?path=/audio-capture/" + name, timeout=120))
            with wave.open(str(path)) as part:
                if part.getparams()[:3] != (2, 2, RATE):
                    sys.exit(f"FAIL capture: {name} is not 16-bit stereo at {RATE} Hz")
                lengths.append(part.getnframes())
                out.writeframes(part.readframes(part.getnframes()))
    if not names or any(length != RATE * 10 for length in lengths[:-1]):
        sys.exit(f"FAIL capture: expected captures of 10 s, found {[length / RATE for length in lengths]}")
    return sum(lengths)


def line_out(name, path):
    return subprocess.Popen(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-f", "avfoundation", "-i", f":{name}",
                             "-c:a", "pcm_s16le", str(path)], stdin=subprocess.PIPE)


def main():
    parser = argparse.ArgumentParser(description="Record the Guest sound on the SD card and check what the files hold")
    parser.add_argument("build", type=Path)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--target")
    parser.add_argument("--seconds", type=int, default=24)
    parser.add_argument("--line-out", metavar="INPUT")
    parser.add_argument("--slow-card", metavar="MS", type=int, default=0)
    arguments = parser.parse_args()
    signal.signal(signal.SIGTERM, lambda number, frame: sys.exit(128 + number))
    build, folder = arguments.build.resolve(), arguments.folder.resolve()
    folder.mkdir(parents=True, exist_ok=True)
    with target.guest(arguments.target, build, build / "signal-speaker-halted.img", folder, arguments.slow_card) as (_, service):
        time.sleep(SETTLE_SECONDS)
        before = set(captures(service)) if "audio-capture" in service.request("files?path=/").decode() else set()
        ended_before = len(ENDED.findall(service.console_log()))
        service.console("record on")
        recorder = line_out(arguments.line_out, folder / "line-out.wav") if arguments.line_out else None
        try:
            time.sleep(arguments.seconds)
        finally:
            service.console("record off")
            if recorder:
                recorder.communicate(b"q", timeout=20)
        ended = mac_process.until(lambda: (found := ENDED.findall(service.console_log()))[ended_before:] and found[-1],
                                  "the recording did not end", 10)
        names = captures(service)
        outcome, frames, lost, pause, slowest = ended[0], *map(int, ended[1:])
        print(f"{frames / RATE:.1f} s recorded, {lost} frames lost, longest pause between blocks {pause / 1000:.1f} ms, "
              f"slowest card write {slowest / 1000:.1f} ms")
        if outcome != "ended" or lost:
            sys.exit("FAIL capture: the recording failed or lost sound")
        if arguments.slow_card and (slowest < arguments.slow_card * 1000 or pause > PAUSE_MS * 1000):
            sys.exit(f"FAIL capture: a card that needs {arguments.slow_card} ms for a write must not stop the Guest for more than {PAUSE_MS} ms")
        if len(names) > FILES:
            sys.exit(f"FAIL capture: {len(names)} captures on the storage, at most {FILES} may stay")
        new = [name for name in names if name not in before]
        held = join(service, new, folder)
    expected = min(frames, (FILES - 1) * 10 * RATE + (frames % (10 * RATE) or 10 * RATE))
    if held != expected:
        sys.exit(f"FAIL capture: the files hold {held} frames, expected {expected}")
    print(f"ok   the last {held / RATE:.1f} s are in {len(new)} captures, {len(names)} on the storage")
    return 0


if __name__ == "__main__":
    sys.exit(main())
