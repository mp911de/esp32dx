import os
import signal
import subprocess
from contextlib import contextmanager


def send(group, sig):
    try:
        os.killpg(group, sig)
        return True
    except ProcessLookupError:
        return False


@contextmanager
def process_group(command, output):
    process = subprocess.Popen(command, stdout=output, stderr=subprocess.STDOUT, start_new_session=True)
    try:
        yield process
    finally:
        send(process.pid, signal.SIGKILL)
        process.wait()
