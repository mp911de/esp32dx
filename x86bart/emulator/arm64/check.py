#!/usr/bin/env python3
import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import guest
import sheet

HERE = Path(__file__).parent
STARTS = {"WIN.COM": "WIN386.EXE"}
EXACT = ("ram", "video", "clocks")


def play_twice(folder, modules, *options):
    for mode, extra in (("run", ["--modules", modules, "--places", folder / "places", *options]), ("interpret", [])):
        (folder / mode).mkdir()
        app.play(mode, *extra, "--steps", folder / "steps", "--pictures", folder / mode, "--report", folder / f"{mode}.json")


def made(folder, key, make):
    if not (folder / "key").exists() or (folder / "key").read_text() != key:
        folder.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=folder.parent) as temp:
            new = Path(temp) / "new"
            new.mkdir()
            make(new)
            (new / "key").write_text(key)
            shutil.rmtree(folder, ignore_errors=True)
            new.rename(folder)
    return folder


def record(folder):
    play_twice(folder, modules)
    pictures = [sorted((folder / mode).iterdir()) for mode in ("run", "interpret")]
    (folder / "pictures.json").write_text(json.dumps([[guest.digest(picture) for picture in side] for side in pictures]))
    if all(pictures):
        sheet.write(folder / "proof.png", list(zip(*pictures)))
    for mode in ("run", "interpret"):
        shutil.rmtree(folder / mode)


def read(path):
    return json.loads(path.read_text()) if path.exists() else {}


def limit():
    ran = [name for name, count in read(proof / "run.json").get("programs", {}).items() if count]
    return guest.INTERPRETER_CLOCKS + max((int(((modules / name).resolve().parent / "overrun").read_text()) for name in ran), default=0)


def differences(folder):
    run, replay = read(folder / "run.json"), read(folder / "interpret.json")
    if not run or not replay:
        return [f"The {'interpreter' if run else 'translated run'} left no report."]
    found = [f"{name} differs: translated {run[name]}, interpreter {replay[name]}" for name in EXACT if run[name] != replay[name]]
    if not run["ok"]:
        found.append("The script failed in the translated run.")
    if not replay["ok"]:
        found.append("The interpreter did not end its steps at the clocks of the translated run.")
    return found


def too_late(folder):
    late = read(folder / "run.json").get("latest", 0)
    return [f"A CPU step ended {late} clocks after its deadline, at most {limit()} are allowed."] if late > limit() else []


def not_translated(folder):
    run = read(folder / "run.json")
    program = f"{STARTS.get(app.program, app.program)}.bart"
    if not run.get("translated"):
        return ["No translated instruction ran."]
    return [f"No instruction of {program} ran."] if (modules / program).exists() and not run["programs"].get(program) else []


def pictures_differ(folder):
    translated, interpreted = json.loads((folder / "pictures.json").read_text())
    return [] if translated and translated == interpreted else ["The pictures differ."]


def plant(folder):
    broken = subprocess.run([sys.executable, "-B", HERE / "plant-fault.py", modules, proof / "places", folder / "modules"], check=False)
    if broken.returncode:
        raise SystemExit("No fault was planted.")
    (folder / "code").mkdir()
    play_twice(folder / "code", folder / "modules")
    if not differences(folder / "code"):
        raise SystemExit("The planted wrong instruction was not reported.")
    (folder / "late").mkdir()
    play_twice(folder / "late", modules, "--delay", str(limit() + 1))
    if not too_late(folder / "late") or differences(folder / "late"):
        raise SystemExit("The planted late step was not reported as late alone.")
    (folder / "result").write_text("\n".join(("Planted wrong instruction:", *differences(folder / "code"), "Planted late step:", *too_late(folder / "late"))))
    for part in ("modules", "code", "late"):
        shutil.rmtree(folder / part)


app, _ = guest.product("Compare an app's translations with the interpreter.", False)
subprocess.run(["cmake", "--build", app.build], check=True)
modules = app.modules()
emulator = [Path(part) for part in guest.machine(app.build, "run") if part != "run"]
checker = [HERE / name for name in ("check.py", "guest.py", "sheet.py", "overrun.py")]
proof = made(app.build / "records" / app.name, guest.digest(app.layer().name, app.script, modules.name, *emulator, *checker), record)
run = read(proof / "run.json")
print(f"{app.name}: {run.get('translated')} instructions translated, latest step {run.get('latest')} of {limit()} clocks", flush=True)
for name, ran in sorted(run.get("programs", {}).items(), key=lambda row: -row[1]):
    if ran:
        print(f"  {name} {ran}")
print(f"Proof: {proof / 'proof.png'}", flush=True)
different = differences(proof)
problems = different + pictures_differ(proof) + too_late(proof) + not_translated(proof)
if problems:
    if different:
        app.play("check", "--modules", modules)
    raise SystemExit("\n".join(problems))
if any(guest.is_flat(modules / line.split()[0]) for line in set((proof / "places").read_text().splitlines())):
    print((made(app.build / "records" / "planted", guest.digest(*emulator, *checker, HERE / "plant-fault.py"), plant) / "result").read_text())
