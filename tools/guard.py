#!/usr/bin/env python3
import fcntl
import json
import os
import signal
import subprocess
import sys
import tempfile
import time
from contextlib import contextmanager
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "firmware/tools"))
from process_group import process_group, send

JOBS = Path(tempfile.gettempdir()) / f"esp386dx-{os.getuid()}-{ROOT.stat().st_ino}"


@contextmanager
def lease(job):
    with (job / "lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        path = job / "state"
        original = path.read_text() if path.exists() else "{}"
        state = json.loads(original)
        yield state
        data = json.dumps(state)
        if data != original:
            temp = job / "pending"
            temp.write_text(data)
            temp.replace(path)


def supervise(job, command, lifetime=300, grace=5):
    with (job / "owner").open("a") as owner:
        fcntl.flock(owner, fcntl.LOCK_EX | fcntl.LOCK_NB)
        watch(job, command, lifetime, grace)


def watch(job, command, lifetime, grace):
    stopping = False

    def cancel(*_):
        nonlocal stopping
        stopping = True

    for sig in (signal.SIGTERM, signal.SIGHUP, signal.SIGINT):
        signal.signal(sig, cancel)
    with (job / "output").open("wb") as log, process_group(command, log) as proc:
        start = time.monotonic()
        with lease(job) as state:
            state.update(pid=proc.pid, program=Path(command[0]).name, start=start,
                         deadline=start + lifetime, status="running", size=0)
        print(job.name, flush=True)
        while proc.poll() is None:
            with lease(job) as state:
                left = state["deadline"] - time.monotonic()
                if stopping or state["status"] == "stopping" or left <= 0:
                    state["status"] = "stopping"
                    break
            time.sleep(min(left, 0.25))
        if proc.returncode is None:
            reason = "expired" if left <= 0 else "stopped"
            send(proc.pid, signal.SIGTERM)
            end = time.monotonic() + grace
            while time.monotonic() < end:
                proc.poll()
                if not send(proc.pid, 0):
                    break
                time.sleep(0.05)
        else:
            reason = "finished"
    with lease(job) as state:
        state.update(status=reason, exit=proc.returncode, end=time.monotonic())


def cpu(group):
    try:
        result = subprocess.run(["ps", "-g", str(group), "-o", "time="], check=False, capture_output=True,
                                text=True, timeout=1)
    except (OSError, subprocess.TimeoutExpired):
        return "unavailable"
    return " + ".join(result.stdout.split()) or "unavailable"


def abandoned(job):
    with (job / "owner").open("a") as owner:
        try:
            fcntl.flock(owner, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return False
        return True


def report(job, action, extension=60):
    with lease(job) as state:
        now = time.monotonic()
        status = state["status"]
        if "end" not in state and abandoned(job):
            message = f"{job.name} supervisor lost. Check for remaining processes in group {state['pid']}."
            if action == "list":
                print(message, file=sys.stderr)
                return
            sys.exit(message)
        size = (job / "output").stat().st_size
        delta = size - state["size"]
        if status == "running" and now < state["deadline"]:
            if action == "ping":
                state["deadline"] = max(state["deadline"], now + extension)
                state["size"] = size
            elif action == "stop":
                state["status"] = status = "stopping"
        elif action == "ping":
            sys.exit(f"{job.name} cannot renew an expired or stopped job")
    elapsed = state.get("end", now) - state["start"]
    remaining = state["deadline"] - now if status == "running" else 0
    print(f"{job.name} {status} {state.get('program', '')} elapsed={elapsed:.1f}s remaining={max(0, remaining):.1f}s "
          f"output={size}B change={delta:+d}B log={job / 'output'}")
    if "exit" in state:
        print(f"exit={state['exit']}")
    elif action == "ping":
        print(f"Group CPU time: {cpu(state['pid'])}. Check whether the process has stalled before renewing.")


def main(args):
    JOBS.mkdir(mode=0o700, exist_ok=True)
    if JOBS.is_symlink() or JOBS.stat().st_uid != os.getuid() or JOBS.stat().st_mode & 0o077:
        sys.exit(f"Unsafe job directory: {JOBS}")
    if args[:1] == ["start"] and len(args) > 1:
        job = Path(tempfile.mkdtemp(dir=JOBS, prefix="job-"))
        with (job / "guard.log").open("w") as errors:
            monitor = subprocess.Popen([sys.executable, "-I", __file__, "_watch", job.name, *args[1:]],
                                       stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=errors,
                                       start_new_session=True, text=True)
            if not monitor.stdout.readline():
                sys.exit((job / "guard.log").read_text() or "Supervisor did not start")
        report(job, "status")
    elif args == ["list"]:
        for path in sorted(JOBS.glob("job-*/state")):
            if "end" not in json.loads(path.read_text()):
                report(path.parent, "list")
    elif len(args) >= 2 and args[1].startswith("job-") and "/" not in args[1]:
        job = JOBS / args[1]
        if args[0] == "_watch" and len(args) > 2 and not (job / "state").exists():
            supervise(job, args[2:])
        elif args[0] in ("ping", "status", "stop") and len(args) == 2 and (job / "state").is_file():
            report(job, args[0])
        else:
            sys.exit("Unknown job or action")
    else:
        sys.exit("Usage: tools/guard.py start COMMAND ... | list | ping ID | status ID | stop ID")


if __name__ == "__main__":
    main(sys.argv[1:])
