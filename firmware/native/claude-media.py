import importlib.util
import sys
from pathlib import Path

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location('net_fat', Path(__file__).with_name('net-fat.py'))
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


def main():
    blank, program, settings, steady, output = map(Path, sys.argv[1:])
    volume = module.Fat(blank.read_bytes())
    volume.add('CLAUDE.EXE', program.read_bytes())
    volume.add('CLAUDE.INI', settings.read_bytes())
    volume.add('STEADY.EXE', steady.read_bytes())
    output.write_bytes(volume.data)
    print('Claude floppy:', output)


if __name__ == '__main__':
    main()
