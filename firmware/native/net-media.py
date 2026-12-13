import importlib.util
import sys
from pathlib import Path

spec = importlib.util.spec_from_file_location('net_fat', Path(__file__).with_name('net-fat.py'))
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


def main():
    boot, crynwr, mtcp, output = map(Path, sys.argv[1:])
    volume = module.Fat(boot.read_bytes())
    volume.add('NE2000.COM', (crynwr / 'DRIVERS/CRYNWR/NE2000.COM').read_bytes())
    volume.add('PING.EXE', (mtcp / 'NET/mTCP/ping.exe').read_bytes())
    volume.add('MTCP.CFG', b'packetint 0x60\r\nipaddr 10.0.2.15\r\nnetmask 255.255.255.0\r\ngateway 10.0.2.2\r\nnameserver 10.0.2.2\r\nhostname guest\r\n')
    volume.add('NET.BAT', b'@echo off\r\nne2000 0x60 9 0x300\r\nif errorlevel 1 goto failed\r\nset MTCPCFG=A:\\MTCP.CFG\r\nping -count 3 1.1.1.1\r\nif errorlevel 1 goto failed\r\necho NET_PASS\r\ngoto end\r\n:failed\r\necho NET_FAIL\r\n:end\r\n')
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(volume.data)
    print('Network floppy:', output)


if __name__ == '__main__':
    main()
