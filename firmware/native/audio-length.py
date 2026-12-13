#!/usr/bin/env python3

import re
import sys
import wave
from pathlib import Path

with wave.open(sys.argv[1], 'rb') as recording:
    frames = recording.getnframes()
ended = re.search(r'\((\d+)\.(\d{6}) Guest seconds\)', Path(sys.argv[2]).read_text())
microseconds = int(ended.group(1)) * 1000000 + int(ended.group(2))
expected = microseconds * 44100 // 1000000
print(f'audio length: {frames} frames for {microseconds} Guest microseconds, expected {expected}')
sys.exit(0 if frames == expected and expected % 128 else 1)
