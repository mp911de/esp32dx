#!/usr/bin/env python3
import subprocess
import sys
from pathlib import Path

import guest

app, _ = guest.product("Compare an app's translations with the interpreter.", False)
modules = app.modules()
if app.drivers:
    executed, fault = app.build / f"{app.name}-executed-places.txt", app.build / f"{app.name}-fault"
    executed.unlink(missing_ok=True)
    if app.play("check", "--modules", modules, "--places", executed).returncode:
        raise SystemExit("The check failed.")
    subprocess.run([sys.executable, "-B", Path(__file__).with_name("plant-fault.py"), modules, executed, fault], check=True)
    broken = app.play("check", "--modules", fault, name="fault")
    if not broken.returncode or not broken.report.get("mismatches"):
        raise SystemExit("The planted fault was not reported.")
ends = []
for mode, options in (("interpret", []), ("run", ["--modules", modules])):
    done = app.play(mode, *options)
    if done.returncode:
        raise SystemExit(f"The {mode} run failed.")
    ends.append(f"ram={done.report['ram']} video={done.report['video']}")
if ends[0] != ends[1]:
    raise SystemExit(f"End state differs: interpreted {ends[0]}, translated {ends[1]}")
