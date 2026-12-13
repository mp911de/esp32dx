import json
import os
import re
import signal
import subprocess
import sys
import time
from pathlib import Path

RESULTS = Path(__file__).resolve().parent.parent / "build" / "gates"
SKIPPED = 77
GRACE_SECONDS = 20


def record(name, **result):
    RESULTS.mkdir(parents=True, exist_ok=True)
    (RESULTS / f"{name}.json").write_text(json.dumps(result) + "\n")


def sample(name, group):
    found = subprocess.run(["pgrep", "-g", str(group), "-f", r"/esp386dx(\.elf|-native)( |$)"], capture_output=True, text=True).stdout.split()
    lines = []
    for pid in found:
        path = RESULTS / f"{name}-sample-{pid}.txt"
        subprocess.run(["sample", pid, "2", "-file", str(path)], capture_output=True)
        lines.append(f"Sample of process {pid} before TERM: {path}\n")
    return "".join(lines).encode()


def run(name, deadline, command):
    RESULTS.mkdir(parents=True, exist_ok=True)
    log = RESULTS / f"{name}.log"
    started = time.monotonic()
    with log.open("wb") as output:
        process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, start_new_session=True)
        os.set_blocking(process.stdout.fileno(), False)
        timed_out = False
        stop = 0.0
        while True:
            chunk = process.stdout.read()
            if chunk:
                output.write(chunk)
                sys.stdout.buffer.write(chunk)
                sys.stdout.flush()
            if process.poll() is not None and not chunk:
                break
            if not timed_out and time.monotonic() - started > deadline:
                timed_out = True
                message = f"FAIL {name} did not end within {deadline} s, stopping it\n".encode()
                message += sample(name, process.pid)
                output.write(message)
                sys.stdout.buffer.write(message)
                os.killpg(process.pid, signal.SIGTERM)
                stop = time.monotonic()
            if timed_out and process.poll() is None and time.monotonic() - stop > GRACE_SECONDS:
                os.killpg(process.pid, signal.SIGKILL)
            time.sleep(0.05)
    try:
        os.killpg(process.pid, signal.SIGKILL)
    except (ProcessLookupError, PermissionError):
        pass
    status = 1 if timed_out else process.returncode
    proofs = re.findall(r"^Proof: (/\S+)", log.read_text(errors="replace"), re.MULTILINE)
    record(name, status=status, log=str(log), proof=proofs[-1] if proofs else None, timed_out=timed_out,
           seconds=round(time.monotonic() - started, 1))
    return status


def summary():
    results = {path.stem: json.loads(path.read_text()) for path in sorted(RESULTS.glob("*.json"))}
    failed = {name: result for name, result in results.items() if result["status"] not in (0, SKIPPED)}
    skipped = {name: result for name, result in results.items() if result["status"] == SKIPPED}
    for name, result in skipped.items():
        print(f"SKIPPED {name}: {result['reason']}")
    for name, result in failed.items():
        reason = result.get("reason") or ("timed out" if result.get("timed_out") else f"status {result['status']}")
        print(f"FAILED {name} ({reason})  log: {result.get('log') or 'none'}  proof: {result.get('proof') or 'none'}")
    print(f"Gates: {len(results) - len(failed) - len(skipped)} passed, {len(failed)} failed, {len(skipped)} skipped")
    return 1 if failed else 0


def main():
    arguments = sys.argv[1:]
    if arguments[:1] == ["start"] and len(arguments) == 1:
        for path in RESULTS.glob("*.json"):
            path.unlink()
        return 0
    if arguments[:1] == ["summary"] and len(arguments) == 1:
        return summary()
    if arguments[:1] == ["skip"] and len(arguments) == 3:
        print(f"SKIPPED {arguments[1]}: {arguments[2]}")
        record(arguments[1], status=SKIPPED, reason=arguments[2])
        return SKIPPED
    if arguments[:1] == ["fail"] and len(arguments) == 3:
        print(f"FAIL {arguments[1]}: {arguments[2]}")
        record(arguments[1], status=1, reason=arguments[2])
        return 1
    if arguments[:1] == ["run"] and len(arguments) > 4 and arguments[3] == "--":
        return run(arguments[1], int(arguments[2]), arguments[4:])
    sys.exit("Usage: gate-run.py start | summary | skip NAME REASON | fail NAME REASON | run NAME DEADLINE_SECONDS -- COMMAND...")


if __name__ == "__main__":
    sys.exit(main())
