import argparse
import hashlib
import json
import runpy
import struct
from pathlib import Path

IMAGES = {
    "dos": "firmware/build/native/dos/msdos622.img",
    "windows": "firmware/build/native/windows/wfw311.img",
    "alleycat": "firmware/build/native/alleycat/game.img",
    "wolf": "software/.bart-corpus-v1/wolf-fd.img",
    "monkey": "firmware/build/native/monkey/game.img",
}


def identity(data):
    return {"bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}


def u16(data, offset):
    return struct.unpack_from("<H", data, offset)[0]


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def object_counts(header, fmt):
    if fmt == "NE":
        count = u16(header, 0x1C)
        offset = u16(header, 0x22)
        if offset + 8 * count > len(header):
            raise ValueError("NE segment table outside file")
        return {
            "segments": count,
            "code_segments": sum(
                not u16(header, offset + 8 * i + 4) & 1 for i in range(count)
            ),
        }
    offset = u32(header, 0x40)
    count = u32(header, 0x44)
    if offset + 24 * count > len(header):
        raise ValueError("LE object table outside file")
    return {
        "objects": count,
        "executable_objects": sum(
            bool(u32(header, offset + 24 * i + 8) & 4) for i in range(count)
        ),
    }


def w3_members(data, offset):
    count = u16(data, offset + 4)
    start = offset + 16
    if start + count * 16 > len(data):
        raise ValueError("W3 directory outside file")
    entries = [struct.unpack_from("<8sII", data, start + i * 16) for i in range(count)]
    members = []
    for i, (name, pos, _) in enumerate(entries):
        end = entries[i + 1][1] if i + 1 < count else len(data)
        if not start + count * 16 <= pos < end <= len(data):
            raise ValueError("invalid W3 member bounds")
        member = data[pos:end]
        if member[:2] != b"LE":
            raise ValueError("unrecognized W3 member format")
        members.append(
            {
                "name": name.rstrip().decode("ascii"),
                "offset": pos,
                **identity(member),
                **object_counts(member, "LE"),
            }
        )
    return members


def classify(path, data, check_mz):
    ext = Path(path).suffix.upper()
    if data.startswith(b"MZ"):
        info = {"format": "MZ"}
        try:
            check_mz(data)
        except ValueError as exc:
            info["mz_warning"] = str(exc)
        if data[28:32] in (b"LZ90", b"LZ91"):
            info["packer_marker"] = data[28:32].decode()
        if len(data) >= 64 and u16(data, 8) >= 4 and u16(data, 24) >= 64:
            offset = u32(data, 60)
            if offset and not 64 <= offset <= len(data) - 2:
                info["secondary_header_warning"] = "pointer outside header range"
                return info
            signature = data[offset : offset + 2]
            if signature in (b"NE", b"LE", b"W3"):
                fmt = signature.decode()
                info.update(format="MZ+" + fmt, secondary_header=offset)
                try:
                    if fmt == "W3":
                        info["members"] = w3_members(data, offset)
                    else:
                        info.update(object_counts(data[offset:], fmt))
                except (ValueError, struct.error) as exc:
                    info["secondary_header_warning"] = str(exc)
        return info
    if data.startswith((b"KWAJ\x88\xf0\x27\xd1", b"SZDD\x88\xf0\x27\x33")):
        return {"format": "compressed " + data[:4].decode()}
    if path in ("IO.SYS", "MSDOS.SYS"):
        return {"format": "raw DOS system image"}
    if ext == ".COM":
        return {"format": "flat COM candidate"}
    if ext in (".SYS", ".DOS") and data[:4] == b"\xff" * 4 and len(data) >= 18:
        return {"format": "DOS device header candidate"}
    if ext in (".LEC", ".LFL", ".WL1"):
        return {"format": "game resource"}
    if path == "CONFIG.SYS" or ext == ".BAT":
        return {"format": "DOS configuration or script"}
    if data.startswith((b"\xffCOUNTRY", b"\xffKEYB")):
        return {"format": "DOS locale data"}
    if ext in (".EXE", ".SYS", ".DLL", ".386", ".DRV", ".OVL", ".BIN", ".D32"):
        return {"format": "unclassified executable or data candidate"}
    return {"format": "other file"}


def main():
    parser = argparse.ArgumentParser(description="Inventory FAT images for translation")
    parser.add_argument(
        "--root", type=Path, default=Path(__file__).resolve().parents[2]
    )
    parser.add_argument("--image", type=Path, help="inventory a single FAT image")
    args = parser.parse_args()
    root = args.root
    images = {args.image.stem: str(args.image)} if args.image else IMAGES
    fat = runpy.run_path(str(root / "firmware/native/net-fat.py"))["Fat"]
    check_mz = runpy.run_path(str(root / "x86bart/tests/check-corpus.py"))["check_mz"]
    embedded_mz = runpy.run_path(str(root / "x86bart/tools/frinc.py"))["members"]
    result = {}
    for name, image in images.items():
        data = (root / image).read_bytes()
        volume = fat(data)
        boot = {
            "VBR": {
                "offset": volume.base,
                **identity(data[volume.base : volume.base + volume.sector]),
            }
        }
        if volume.base:
            boot["MBR"] = {"offset": 0, **identity(data[:512])}
        files = {}
        for path in sorted(volume.files()):
            content = volume.read(path)
            files[path] = {**identity(content), **classify(path, content, check_mz)}
            if members := list(embedded_mz(content)):
                files[path]["embedded_mz_candidates"] = members
        result[name] = {
            "image": image,
            **identity(data),
            "boot_sectors": boot,
            "files": files,
        }
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
