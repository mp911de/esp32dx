#!/usr/bin/env python3

import sys
import zipfile
from pathlib import Path

archive, folder = Path(sys.argv[1]), Path(sys.argv[2])
folder.mkdir(parents=True)
with zipfile.ZipFile(archive) as source:
    for entry in source.infolist():
        name = entry.filename
        if entry.is_dir() or '/' in name or '\\' in name or name.startswith('.') or not name.isascii():
            raise ValueError('Unexpected archive member: ' + repr(name))
        (folder / name.upper()).write_bytes(source.read(entry))
