import importlib.util
import json
import sys
from pathlib import Path

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location('net_fat', Path(__file__).with_name('net-fat.py'))
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


def main():
    image, folder = Path(sys.argv[1]), Path(sys.argv[2])
    volume = module.Fat(image.read_bytes())
    chats = sorted(name for name in volume.files() if name.startswith('CLAUDE/CHAT'))
    for name in chats:
        data = volume.read(name)
        roles = [m['role'] for m in json.loads(data.decode('cp1252'))['messages']]
        expected = ['user', 'assistant'] * (len(roles) // 2)
        if not roles or roles != expected:
            raise SystemExit(f'{name}: roles do not alternate in complete pairs: {roles}')
        (folder / name.split('/')[1].lower()).write_bytes(data)
        print(name, 'turns', len(roles) // 2)
    print('Stored chats:', len(chats))


if __name__ == '__main__':
    main()
