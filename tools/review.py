#!/usr/bin/env python3
import argparse
import fcntl
import json
import os
import re
import signal
import subprocess
import sys
import time
from contextlib import contextmanager
from pathlib import Path

PREFIX = "crit resume "


def require(condition, message):
    if not condition:
        raise ValueError(message)


@contextmanager
def board_lock():
    fd = os.open("backlog", os.O_RDONLY)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX)
        yield
    finally:
        os.close(fd)


def ticket(number):
    return json.loads(subprocess.check_output(["backlog", "task", "view", number, "--json"]))["task"]


def session_id(task):
    ids = [r.removeprefix(PREFIX) for r in task["references"] if r.startswith(PREFIX)]
    if not ids:
        return None
    require(len(ids) == 1 and re.fullmatch("[a-f0-9]{12}", ids[0]), "Invalid or ambiguous Crit reference")
    return ids[0]


def update(task, key, url=None):
    previous = session_id(task)
    require(previous in (None, key), "Ticket already refers to another Crit session")
    args = []
    if not previous and url:
        args.extend(["--add-ref", PREFIX + key])
    for ref in task["references"]:
        if re.fullmatch(rf"http://127\.0\.0\.1:\d+/#crit-{key}", ref) and ref != url:
            args.extend(["--remove-ref", ref])
    if url and url not in task["references"]:
        args.extend(["--add-ref", url])
    if args:
        subprocess.run(["backlog", "task", "edit", task["id"], *args], check=True)


def status(tree):
    return json.loads(subprocess.check_output(["crit", "status", "--json"], cwd=tree))


def identity(info):
    key = Path(info["review_file"]).parent.name
    require(info["branch"] and re.fullmatch("[a-f0-9]{12}", key), "Expected a Crit branch session")
    return key


def binding(key):
    state = Path(os.environ.get("XDG_STATE_HOME") or Path.home() / ".local/state")
    return state / "esp386dx" / "reviews" / key


def worktree(task, key, tree):
    path = binding(key)
    if path.exists():
        record = json.loads(path.read_text())
        require(record["task"] == task["id"], "This branch belongs to another review ticket")
        known = Path(record["worktree"])
        require(tree is None or known == tree, "Worktree differs from the original review")
        return known
    if tree is None:
        review = Path(status(Path.cwd())["review_file"]).parents[1] / key / "review.json"
        require(review.is_file(), "Missing local review. Use create with the original worktree")
        tree = Path(json.loads(review.read_text())["cwd"])
    return tree


def stop(tree, key, port=None):
    info = status(tree)
    require(identity(info) == key, "The worktree branch changed. Refusing to stop another session")
    daemon = info["daemon"]
    if daemon["running"] and port in (None, daemon["port"]):
        subprocess.run(["crit", "stop"], cwd=tree, check=True)


def start(tree, key):
    proc = subprocess.Popen(
        ["crit", "--base-branch", "main", "--no-open", "--host", "127.0.0.1", "--port", "0"],
        cwd=tree,
        stdout=subprocess.DEVNULL,
    )
    try:
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline and proc.poll() is None:
            info = status(tree)
            require(identity(info) == key, "Branch changed during startup")
            if info["daemon"]["running"]:
                return proc, info["daemon"]["port"]
            time.sleep(0.1)
        raise ValueError("Crit did not start")
    except BaseException:
        proc.terminate()
        proc.wait()
        raise


def run(args):
    proc = None
    try:
        with board_lock():
            task = ticket(args.task)
            key = session_id(task)
            tree = args.worktree.resolve() if args.worktree else None
            require(tree or key, "No Crit session on this ticket. Use create first")
            if tree:
                actual = identity(status(tree))
                require(key in (None, actual), "Worktree does not match the ticket's Crit session")
                key = actual
            tree = worktree(task, key, tree)
            if args.action == "close":
                stop(tree, key)
                update(task, key)
                return
            info = status(tree)
            require(identity(info) == key, "Worktree no longer matches this session")
            path = binding(key)
            if info["daemon"]["running"]:
                port = info["daemon"]["port"]
            else:
                proc, port = start(tree, key)
            url = f"http://127.0.0.1:{port}/#crit-{key}"
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(json.dumps({"task": task["id"], "worktree": str(tree)}))
            update(ticket(task["id"]), key, url)
            print(f"{task['id']}  {key}  {url}", flush=True)
        if proc:
            proc.wait()
    finally:
        if proc:
            with board_lock():
                stop(tree, key, port)
                current = ticket(task["id"])
                if url in current["references"]:
                    update(current, key)
            proc.wait(timeout=5)


def main():
    parser = argparse.ArgumentParser(description="Manage local Crit reviews from a Backlog board")
    commands = parser.add_subparsers(dest="action", required=True)
    create = commands.add_parser("create", aliases=["open"])
    create.add_argument("task")
    create.add_argument("worktree", type=Path)
    for action in ("resume", "close"):
        command = commands.add_parser(action)
        command.add_argument("task")
        command.set_defaults(worktree=None)
    args = parser.parse_args()
    require(re.fullmatch(r"(TASK-)?[0-9]+", args.task), "Expected a task number or TASK-ID")
    os.environ.update(CRIT_NO_UPDATE_CHECK="1", CRIT_NO_INTEGRATION_CHECK="1")
    run(args)


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, signal.default_int_handler)
    try:
        main()
    except KeyboardInterrupt:
        sys.exit("Review interrupted")
    except (ValueError, KeyError, OSError, subprocess.SubprocessError) as error:
        sys.exit(str(error))
