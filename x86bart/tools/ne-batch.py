import argparse
import concurrent.futures
import csv
import hashlib
import os
import re
import runpy
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

import win16
from neindex import RECORD, identifier
from rvmodule import publish

TOOLS = Path(__file__).resolve().parent
OFFSETS = (0, 16, 32, 64, 128, 256, 512, 1024, 2048)


def inputs(path):
    if path.is_dir():
        for p in sorted(path.rglob("*")):
            if p.is_file():
                yield p.relative_to(path).as_posix(), p.read_bytes()
    elif path.suffix.lower() == ".img":
        fat_type = runpy.run_path(str(TOOLS.parents[1] / "firmware/native/net-fat.py"))[
            "Fat"
        ]
        fat = fat_type(path.read_bytes())
        for name in sorted(fat.files()):
            yield name, fat.read(name)
    else:
        yield path.name, path.read_bytes()


def segments(path, selected):
    found = set()
    for name, raw in inputs(path):
        if selected and name.casefold() not in selected:
            continue
        if len(raw) < 64 or raw[:2] != b"MZ":
            continue
        ne = struct.unpack_from("<I", raw, 60)[0]
        if raw[ne : ne + 2] != b"NE":
            continue
        if ne + 64 > len(raw):
            raise ValueError(f"{name}: truncated NE header")
        found.add(name.casefold())
        count = struct.unpack_from("<H", raw, ne + 28)[0]
        start = ne + struct.unpack_from("<H", raw, ne + 34)[0]
        if start + 8 * count > len(raw):
            raise ValueError(f"{name}: truncated NE segment table")
        for i in range(count):
            sector, _, flags, _ = struct.unpack_from("<4H", raw, start + 8 * i)
            if sector and not flags & 1:
                yield name, raw, i + 1
    if selected - found:
        raise ValueError("missing NE files: " + ", ".join(sorted(selected - found)))
    if not found:
        raise ValueError("no NE files")


def module(item, options, folder):
    name, raw, ordinal = item
    with tempfile.TemporaryDirectory(dir=folder) as temp:
        work = Path(temp)
        try:
            image, fixes = win16.code_segment(raw, ordinal)
            options_at = [
                p
                for p in OFFSETS
                if p + 8 <= len(image) and fixes.isdisjoint(range(p, p + 8))
            ]
            if not options_at:
                raise ValueError("no relocation-free catalog key")
            at = max(options_at, key=lambda p: len(set(image[p : p + 8])))
            sites = win16.emit(work, raw, ordinal, 0x2000)
        except (ValueError, struct.error) as error:
            return (name, ordinal, 0, "", str(error)), None
        shutil.copyfile(TOOLS.parent / "runtime/aot_gen.h", work / "aot_gen.h")
        (work / "aot_rt.c").touch()
        publish(
            work,
            options.flags,
            options.key_dir,
            options.generation,
            work / "signed.bin",
            optimize=True,
            quiet=True,
        )
        source = work / "module/module.bin"
        payload = source.read_bytes()
        id1, id2 = identifier(options.publisher, payload)
        dest = folder / f"b{id1:08x}{id2:08x}.bin"
        os.replace(work / "signed.bin", dest)
        if options.host:
            subprocess.run(
                [
                    "cc",
                    "-O2",
                    "-dynamiclib",
                    "aot_tab.c",
                    "aot_cold0.c",
                    "-o",
                    work / "module.dylib",
                ],
                cwd=work,
                check=True,
            )
            os.replace(work / "module.dylib", str(dest) + ".dylib")
        k1, k2 = struct.unpack_from("<II", image, at)
        anchors = struct.unpack_from("<3H", payload, 196)
        last = struct.unpack_from("<H", payload, 250)[0]
        row = (at, k1, k2, id1, id2, *anchors, last, payload[202:250])
        return (name, ordinal, sites, dest.name, ""), row


def main():
    parser = argparse.ArgumentParser(
        description="Build a Win16 SD catalog from an NE executable, directory tree or FAT disk image."
    )
    parser.add_argument("input", type=Path)
    parser.add_argument(
        "output", type=Path, help="new output directory to install as ne in the SD root"
    )
    parser.add_argument("--flags", type=Path, required=True)
    parser.add_argument("--key-dir", type=Path, required=True)
    parser.add_argument("--generation", type=int, default=1)
    parser.add_argument(
        "--only",
        action="append",
        default=[],
        metavar="PATH",
        help="select an NE file by its input-relative path, repeatable",
    )
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument(
        "--host", action="store_true", help="also compile native Mac replay libraries"
    )
    args = parser.parse_args()
    args.flags = args.flags.resolve()
    args.key_dir = args.key_dir.resolve()
    if (
        not (args.key_dir / "lab.pem").is_file()
        or not 1 <= args.generation <= 0xFFFFFFFF
        or not 1 <= args.jobs <= 32
    ):
        parser.error(
            "expected a signing key, target machine flags, positive generation and 1..32 workers"
        )
    dest = args.output.resolve()
    if dest.exists():
        parser.error("output already exists")
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        folder = Path(tmp) / "ne"
        folder.mkdir()
        args.publisher = bytes(
            int(x) for x in (args.key_dir / "public.h").read_text().strip().split(",")
        )
        if len(args.publisher) != 65 or args.publisher[0] != 4:
            raise ValueError("invalid publisher key")
        (folder / "publisher.key").write_bytes(args.publisher)
        owners = {}
        manifest = []
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
            jobs = [
                pool.submit(module, item, args, folder)
                for item in segments(
                    args.input,
                    {name.replace("\\", "/").casefold() for name in args.only},
                )
            ]
            for job in concurrent.futures.as_completed(jobs):
                info, row = job.result()
                owner = ""
                if row:
                    name = info[0]
                    stem = re.sub(r"[^a-z0-9._-]", "_", Path(name).name.lower())[:24]
                    tag = hashlib.sha256(name.casefold().encode()).hexdigest()[:16]
                    owner = f"{stem}-{tag}.idx"
                    owners.setdefault(owner, []).append(row)
                manifest.append((*info, owner))
        if not owners:
            raise ValueError("no eligible segments")
        for owner, entries in owners.items():
            rows = sorted(set(entries))
            with (folder / owner).open("wb") as stream:
                stream.write(struct.pack("<4sII", b"BNE1", RECORD.size, len(rows)))
                for row in rows:
                    stream.write(RECORD.pack(*row))
        with (folder / "segments.csv").open("w", newline="") as stream:
            writer = csv.writer(stream)
            writer.writerow(("file", "segment", "sites", "module", "reason", "catalog"))
            writer.writerows(sorted(manifest))
        folder.rename(dest)
        print(
            f"{sum(bool(r[3]) for r in manifest)}/{len(manifest)} segments, "
            f"{len({r[3] for r in manifest if r[3]})} distinct payloads, {sum(r[2] for r in manifest)} sites"
        )


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, struct.error, subprocess.SubprocessError) as error:
        sys.exit(str(error))
