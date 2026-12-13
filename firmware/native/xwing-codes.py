#!/usr/bin/env python3

import json
import sys
from pathlib import Path

COLOUR = (88, 223, 255)
CELLS = ((262, 316), (334, 388), (406, 460))
ROWS = (186, 226)


def cells(path):
    data = Path(path).read_bytes()
    fields = data.split(maxsplit=4)
    width, height = int(fields[1]), int(fields[2])
    pixels = data[len(data) - width * height * 3:]
    result = []
    for left, right in CELLS:
        points = [(x, y) for y in range(*ROWS) for x in range(left, right)
                  if tuple(pixels[(y * width + x) * 3:(y * width + x) * 3 + 3]) == COLOUR]
        if not points:
            return None
        x0, y0 = min(x for x, _ in points), min(y for _, y in points)
        x1, y1 = max(x for x, _ in points), max(y for _, y in points)
        mask = {(x - x0, y - y0) for x, y in points}
        result.append('/'.join(''.join('#' if (x, y) in mask else '.' for x in range(x1 - x0 + 1)) for y in range(y1 - y0 + 1)))
    return result


def main():
    table = json.loads(Path(sys.argv[1]).read_text())
    codes = {' '.join(entry['symbols']): entry for entry in table['codes']}
    if sys.argv[2] == '--frame':
        shapes = cells(sys.argv[3])
        if shapes is None:
            print('NO_QUESTION')
            return 2
        names = {shape: name for name, shape in table['shapes'].items()}
        symbols = [names.get(shape, '?' + shape) for shape in shapes]
    else:
        symbols = [name.upper() for name in sys.argv[2:5]]
    entry = codes.get(' '.join(symbols))
    if entry is None:
        print('UNKNOWN ' + ' '.join(symbols))
        return 1
    if '--keys' in sys.argv:
        print(','.join(f"{table['keys'][letter]},-{table['keys'][letter]}" for letter in entry['name'].lower()))
    else:
        print(entry['name'])
    print(f"{' '.join(symbols)} page {entry['page']} {entry['corner']} {entry['state']}", file=sys.stderr)
    return 0


if __name__ == '__main__':
    sys.exit(main())
