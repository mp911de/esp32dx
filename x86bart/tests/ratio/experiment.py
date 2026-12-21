import argparse
import fcntl
import os
import shutil
import signal
import stat
import subprocess
import sys
from pathlib import Path

from population import PROGRAMS

HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parents[2] / "firmware"
SLOT = FIRMWARE / "build/ratio-experiment"
BUDGET = 2 << 30
sys.path.insert(0, str(FIRMWARE / "tools"))
from process_group import send


def allocated(path):
    try:
        info = path.lstat()
        total = info.st_blocks * 512
        if stat.S_ISDIR(info.st_mode):
            total += sum(allocated(child) for child in path.iterdir())
        return total
    except FileNotFoundError:
        return 0


def clear(slot):
    run, owner = slot / "run", slot / "owner"
    if not os.path.lexists(run) and not os.path.lexists(owner):
        return
    if (
        owner.is_symlink()
        or not owner.is_file()
        or run.is_symlink()
        or not run.is_dir()
    ):
        raise ValueError(f"Unrecognized experiment slot: {slot}")
    info = run.stat()
    if owner.read_text() != f"x86bart {info.st_dev} {info.st_ino}\n" or run.is_mount():
        raise ValueError(f"Not an owned experiment: {run}")
    shutil.rmtree(run)
    owner.unlink()


def seed(inputs, run, budget):
    cache = inputs.with_name(inputs.name + "-gate")
    source = cache / "modules"
    lock = cache / "lock"
    if (
        cache.is_symlink()
        or lock.is_symlink()
        or not lock.is_file()
        or not source.is_dir()
    ):
        return
    with lock.open("rb") as stream:
        try:
            fcntl.flock(stream, fcntl.LOCK_SH | fcntl.LOCK_NB)
        except BlockingIOError:
            return
        if source.is_symlink() or any(p.is_symlink() for p in source.rglob("*")):
            return
        if allocated(source) < budget // 8:
            shutil.copytree(source, run / "ratio-gate/modules", symlinks=True)


def experiment(inputs, mac, rom=None, *, slot=SLOT, budget=BUDGET):
    inputs, mac = inputs.resolve(), mac.resolve()
    run = slot / "run"
    ratio = run / "ratio"
    peak = stopped = retained = 0

    def stop(signum, frame):
        nonlocal stopped
        stopped = 128 + signum

    def sample():
        nonlocal peak, stopped
        peak = max(peak, allocated(run))
        if not stopped and peak >= budget * 7 // 8:
            print(f"Stopping at scratch high water, budget {budget} bytes.", flush=True)
            stopped = 3

    def execute(script, *args):
        sample()
        if stopped:
            return stopped
        command = [sys.executable, "-B", HERE / script, *args]
        with subprocess.Popen(
            command,
            cwd=run,
            env=dict(os.environ, TMPDIR=str(run / "tmp")),
            start_new_session=True,
            pass_fds=(lease,),
        ) as proc:
            try:
                while not stopped:
                    try:
                        proc.wait(timeout=0.2)
                        break
                    except subprocess.TimeoutExpired:
                        sample()
            finally:
                send(proc.pid, signal.SIGKILL)
                proc.wait()
                sample()
        return stopped or proc.returncode

    def gates():
        (run / "tmp").mkdir()
        (run / "baseline").symlink_to(inputs.parent / "baseline")
        seed(inputs, run, budget)
        if rom:
            status = execute("record.py", inputs, mac, rom.resolve(), ratio)
            if status:
                return status
            if ratio.is_symlink() or not ratio.is_dir():
                raise ValueError("Recorder did not publish a workload")
        else:
            ratio.mkdir()
            for item in ("flags", *PROGRAMS):
                (ratio / item).symlink_to(inputs / item)
        ratios = execute("check.py", "ratios", ratio, mac)
        limit = execute("check.py", "limit", ratio, mac)
        print(f"ratios exit {ratios}, limit exit {limit}", flush=True)
        return stopped or ratios or limit

    slot.mkdir(mode=0o700, parents=True, exist_ok=True)
    lease = os.open(slot, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        info = os.fstat(lease)
        if info.st_uid != os.getuid() or info.st_mode & 0o077:
            raise ValueError(f"Unsafe experiment slot: {slot}")
        fcntl.flock(lease, fcntl.LOCK_EX | fcntl.LOCK_NB)
        previous = {
            sig: signal.signal(sig, stop) for sig in (signal.SIGTERM, signal.SIGINT)
        }
        try:
            clear(slot)
            run.mkdir(mode=0o700)
            info = run.stat()
            with (slot / "owner").open("x") as owner:
                owner.write(f"x86bart {info.st_dev} {info.st_ino}\n")
            try:
                return gates()
            finally:
                sample()
                try:
                    clear(slot)
                finally:
                    retained = allocated(run)
        finally:
            for sig, handler in previous.items():
                signal.signal(sig, handler)
    finally:
        os.close(lease)
        print(
            f"Scratch bytes: sampled peak {peak}, retained {retained}",
            flush=True,
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(
        description="Run both ratio Gates in disposable scratch. Polling can miss short peaks."
    )
    parser.add_argument("inputs", type=Path)
    parser.add_argument("mac", type=Path)
    parser.add_argument("--rom", type=Path)
    args = parser.parse_args()
    try:
        sys.exit(experiment(args.inputs, args.mac, args.rom))
    except BlockingIOError:
        parser.error("another ratio experiment holds the scratch slot")
