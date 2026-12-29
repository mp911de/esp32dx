# Copyright (C) 2003, 2004, 2005, 2006, 2008, 2009 Dean Beeler, Jerome Fisher
# Copyright (C) 2011-2026 Dean Beeler, Jerome Fisher, Sergey V. Mikayev
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU Lesser General Public License as published by
# the Free Software Foundation, either version 2.1 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU Lesser General Public License for more details.
#
# You should have received a copy of the GNU Lesser General Public License
# along with this program.  If not, see <http://www.gnu.org/licenses/>.

import hashlib
import math
import struct
from pathlib import Path


def mt32_tables():
    def single(value):
        return struct.unpack("<f", struct.pack("<f", value))[0]

    def log2(value):
        return single(math.log2(single(value)))

    levels = [
        min(int(single(single(2 - single(math.log10(at + 1))) * 128) + 1.0), 255)
        for at in range(101)
    ]
    times = [64] + [math.ceil(single(64 + log2(at) * 8)) for at in range(1, 256)]
    volumes = [255] + [int(106.31 - 16 * log2(at)) for at in range(1, 101)]
    widths = [int(single(single(at * 255 / 100) + 0.5)) for at in range(101)]
    exp9 = [
        int(single(8191.5 - single(2.0 ** (13 + ~at / 512)))) for at in range(512)
    ]
    steps = [8191] + [8191 - value for value in exp9]
    exp = [
        steps[(at >> 3) + 1]
        + ((steps[at >> 3] - steps[(at >> 3) + 1]) * (~at & 7) >> 3)
        for at in range(4096)
    ]
    angle = single(math.pi)
    log_sine = [8191] + [
        int(
            single(
                0.5
                - log2(math.sin(single(single((at + 0.5) / 1024) * angle))) * 1024
            )
        )
        for at in range(1, 512)
    ]
    sine = [exp[value << 2 & 4095] >> (value >> 10) for value in log_sine] + [8191]
    wave = [sine[~at & 511 if at & 512 else at & 511] for at in range(1024)]
    decay = (31, 16, 12, 8, 5, 3, 2, 1)
    return (
        bytes(levels + times + volumes + widths)
        + struct.pack("<x5633H", *exp9, *log_sine, *exp, *sine)
        + struct.pack("<2048h", *wave, *(-value for value in wave))
        + bytes(decay)
    )


def mt32_image(control, pcm):
    control, pcm = Path(control).read_bytes(), Path(pcm).read_bytes()
    order = (0, 9, 1, 2, 3, 4, 5, 6, 7, 10, 11, 12, 13, 14, 15, 8)
    decoded, linear = [], []
    for high, low in zip(pcm[0::2], pcm[1::2]):
        word = high << 8 | low
        log = sum((word >> (15 - bit) & 1) << (15 - at) for at, bit in enumerate(order))
        level = min((32787 - (log & 32767)) << 1, 65535)
        sample = int(16382.0 * 2.0 ** (-level / 4096.0) + 0.5)
        decoded.append(log - 65536 if log & 32768 else log)
        linear.append(-sample if log & 32768 else sample)
    samples = struct.pack(f"<{len(decoded) * 2}h", *decoded, *linear)
    digest = hashlib.sha1(pcm).hexdigest().encode()
    return struct.pack("<II44s", len(control), len(pcm), digest) + control + samples + mt32_tables()
