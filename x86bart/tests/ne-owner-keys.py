import argparse
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from win16 import code_segment


def windows(image, unavailable, allow_overlap):
    eligible = [
        p
        for p in range(len(image) - 15)
        if unavailable.isdisjoint(range(p, p + 16)) and len(set(image[p : p + 16])) >= 8
    ]
    for order in (
        sorted(eligible, key=lambda p: -len(set(image[p : p + 16]))),
        eligible,
    ):
        selected = []
        for p in order:
            if all(abs(p - q) >= 16 for q in selected):
                selected.append(p)
                if len(selected) == 3:
                    return selected
    if allow_overlap and len(eligible) >= 3 and eligible[-1] - eligible[0] >= 8:
        return [eligible[0], eligible[len(eligible) // 2], eligible[-1]]
    raise ValueError("fewer than three independent 16-byte windows")


def file_segments(data):
    if data[:2] != b"MZ" or len(data) < 64:
        raise ValueError("expected an MZ header")
    ne = struct.unpack_from("<I", data, 60)[0]
    if data[ne : ne + 2] != b"NE":
        raise ValueError("expected an NE header")
    count = struct.unpack_from("<H", data, ne + 28)[0]
    table = ne + struct.unpack_from("<H", data, ne + 34)[0]
    return count, [
        segment
        for segment in range(1, count + 1)
        if not struct.unpack_from("<H", data, table + 8 * (segment - 1) + 4)[0] & 1
    ]


def original_segment(data, segment):
    image, mutable = code_segment(data, segment)
    for match in re.finditer(rb"\x1e\x58\x90|\x8c\xd8\x90", image):
        mutable.update(range(match.start(), match.end()))
    return image, mutable


def corpus_segments(corpus):
    images = {}
    for path in corpus.rglob("*"):
        if not path.is_file():
            continue
        candidate = path.read_bytes()
        try:
            _, segments = file_segments(candidate)
        except ValueError:
            continue
        for segment in segments:
            images[candidate, segment] = path, *original_segment(candidate, segment)
    return images


def check_competitors(images, data, segment, image, positions):
    if (data, segment) not in images:
        raise ValueError("the supplied executable is absent from the installed corpus")
    for (candidate, other), (path, other_image, mutable) in images.items():
        if (candidate == data and other == segment) or abs(
            len(image) - len(other_image)
        ) >= 256:
            continue
        if all(
            i in mutable or (i < len(other_image) and image[i] == other_image[i])
            for pos in positions
            for i in range(pos, pos + 16)
        ):
            raise ValueError(f"segment {segment} also matches {path} segment {other}")


def keys(data, baseline, corpus=None):
    count, segments = file_segments(data)
    result = bytearray((count + 1) * 128)
    if len(baseline) != len(result):
        raise ValueError(
            "primary key table must have one record per NE segment plus record zero"
        )
    images = corpus_segments(corpus) if corpus is not None else None
    for segment in segments:
        image, unavailable = original_segment(data, segment)
        record = 128 * segment
        if baseline[record + 4]:
            for start in struct.unpack_from("<3H", baseline, record + 68):
                unavailable.update(range(start, start + 16))
        try:
            positions = windows(
                image, unavailable, corpus is not None and not baseline[record + 4]
            )
        except ValueError as error:
            raise ValueError(f"unresolved code segment {segment}: {error}") from error
        if images is not None:
            check_competitors(images, data, segment, image, positions)
        result[record + 4] = 1
        struct.pack_into("<3H", result, record + 68, *positions)
        struct.pack_into("<H", result, record + 122, len(image) - 1)
        struct.pack_into("<H", result, record + 126, 16)
        for index, start in enumerate(positions):
            offset = record + 74 + index * 16
            result[offset : offset + 16] = image[start : start + 16]
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(
        description="Generate disjoint NE image keys for original x86 owner tracing"
    )
    parser.add_argument("executable", type=Path)
    parser.add_argument("primary_keys", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--corpus", type=Path)
    args = parser.parse_args()
    try:
        if args.corpus is not None and not args.corpus.is_dir():
            raise ValueError("missing installed corpus directory")
        args.output.write_bytes(
            keys(
                args.executable.read_bytes(),
                args.primary_keys.read_bytes(),
                args.corpus,
            )
        )
    except (OSError, ValueError, struct.error) as error:
        parser.exit(1, f"{error}\n")
