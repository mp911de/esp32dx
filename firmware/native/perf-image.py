#!/usr/bin/env python3
import importlib.util
import os
import struct
import sys
from pathlib import Path

PERF_IMAGE_VERSION = 1
FLOPPY_BYTES = 1474560

spec = importlib.util.spec_from_file_location('net_fat', Path(__file__).with_name('net-fat.py'))
net_fat = importlib.util.module_from_spec(spec)
spec.loader.exec_module(net_fat)


def version_text():
    return f'perf.img version {PERF_IMAGE_VERSION}'


def main():
    freedos, topbench, output = map(Path, sys.argv[1:])
    source = net_fat.Fat(freedos.read_bytes())
    data = bytearray(FLOPPY_BYTES)
    data[:512] = source.data[:512]
    data[39:43] = struct.pack('<I', 0x20000101)
    data[43:54] = f'PERF{PERF_IMAGE_VERSION}'.ljust(11).encode('ascii')
    volume = net_fat.Fat(data)
    for copy in range(volume.fats):
        offset = volume.fat + copy * volume.fat_sectors * volume.sector
        volume.data[offset:offset + 3] = b'\xf0\xff\xff'
    volume.add('KERNEL.SYS', source.read('KERNEL.SYS'))
    volume.add('COMMAND.COM', source.read('FREEDOS/BIN/COMMAND.COM'))
    volume.add('FDCONFIG.SYS', b'SWITCHES=/N /F\r\nSHELL=A:\\COMMAND.COM A:\\ /E:512 /P=A:\\AUTOEXEC.BAT\r\n')
    volume.add('AUTOEXEC.BAT', f'@ECHO OFF\r\nECHO {version_text()}\r\nTOPBENCH\r\n'.encode('ascii'))
    volume.add('VERSION', f'{version_text()}\r\n'.encode('ascii'))
    volume.add('TOPBENCH.EXE', (topbench / 'TOPBENCH.EXE').read_bytes())
    volume.add('DATABASE.INI', (topbench / 'DATABASE.INI').read_bytes())
    output.parent.mkdir(parents=True, exist_ok=True)
    partial = output.with_suffix('.partial')
    partial.write_bytes(volume.data)
    os.replace(partial, output)
    print('Performance floppy:', output, version_text())


if __name__ == '__main__':
    main()
