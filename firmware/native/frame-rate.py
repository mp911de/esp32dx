#!/usr/bin/env python3

import hashlib
import itertools
import sys
from pathlib import Path

folder, prefix, spacing_ms = Path(sys.argv[1]), sys.argv[2], int(sys.argv[3])
frames = sorted(folder.glob(prefix + '*.ppm'))
digests = [hashlib.sha256(frame.read_bytes()).hexdigest() for frame in frames]
changes = sum(1 for before, after in itertools.pairwise(digests) if before != after)
seconds = (len(frames) - 1) * spacing_ms / 1000
print(f'{changes} frame changes in {seconds:.2f} Guest seconds: {changes / seconds:.1f} per Guest second')
for frame in frames[1:-1]:
    frame.unlink()
    frame.with_name(frame.name + '.txt').unlink(missing_ok=True)
sys.exit(0 if changes else 1)
