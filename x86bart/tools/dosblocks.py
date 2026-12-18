import os
import re
import shutil
import struct
import subprocess


def generate(args, directory, image, lo, starts, delta, fixups, continuations=()):
    directory.mkdir()
    lo += delta * 16
    image = bytearray(image)
    for off in fixups:
        word = struct.unpack_from("<H", image, off)[0]
        struct.pack_into("<H", image, off, (word + delta) & 65535)
    ram = bytearray(0x110000)
    ram[lo : lo + len(image)] = image
    mem, seeds = directory / "mem.bin", directory / "seeds.txt"
    mem.write_bytes(ram)
    seeds.write_text(
        f"range {lo:x} {lo + len(image):x}\n"
        + "".join(f"fixup {(lo + off) >> 4:x} {(lo + off) & 15:x}\n" for off in fixups)
        + "".join(
            f"{'entry' if (cs, ip) in continuations else 'proc'} {(cs + delta) & 65535:x} {ip:x}\n"
            for cs, ip in sorted(set(starts))
        )
    )
    subprocess.run(
        [
            args.qgen,
            "-accel",
            "tcg",
            "-M",
            "isapc",
            "-cpu",
            "486",
            "-L",
            args.bios,
            "-display",
            "none",
            "-S",
            "-nodefaults",
        ],
        env=dict(
            os.environ, AOT_MEM=str(mem), AOT_LIST=str(seeds), AOT_OUT=str(directory)
        ),
        check=True,
        timeout=120,
    )
    if (directory / "aot_image.bin").read_bytes() != image:
        raise ValueError("qgen returned a different guest image")
    return "\n".join((directory / f"aot_gen{i}.c").read_text() for i in range(16))


def tables(directory, lo, length, delta, limit=1024):
    entries, ranges = [], []
    lo += delta * 16
    for line in (directory / "aot_tab.inc").read_text().splitlines():
        entry = re.fullmatch(r"E\((0x[0-9a-f]+), (\d+), (\d+)\)", line)
        if entry:
            key, fn, label = (int(value, 0) for value in entry.groups())
            if not lo <= (key >> 16) * 16 + (key & 65535) < lo + length:
                raise ValueError("dispatch outside DOS image")
            entries.append(((key - (delta << 16)) & 0xFFFFFFFF, fn, label))
            continue
        extent = re.fullmatch(r"F\((\d+), (0x[0-9a-f]+), (0x[0-9a-f]+)\)", line)
        if not extent:
            raise ValueError("invalid qgen table record")
        fn, start, end = (int(value, 0) for value in extent.groups())
        if fn != len(ranges) or not lo <= start < end <= lo + length:
            raise ValueError("invalid translated block extent")
        ranges.append((start - lo, end - lo))
    if not 0 < len(ranges) <= limit or any(
        fn >= len(ranges) for ip, fn, label in entries
    ):
        raise ValueError("unsupported block count or dispatch index")
    return entries, ranges


def relocate_code(code, other, delta, words):
    pair = re.compile(r"(s->sel\[1\] = (0x[0-9a-f]+)u;\s+cs_base = )(0x[0-9a-f]+)u;")

    def cs_base(match):
        if int(match[2], 16) * 16 == int(match[3], 16):
            return match[1] + "(u32)s->sel[1] * 16u;"
        return match[0]

    token = re.compile(r"[LX][0-9a-f]{8}(?:_[0-9]+)?|0x[0-9a-f]+u?|[A-Za-z_]\w*|\s+|.")
    left = token.findall(pair.sub(cs_base, code))
    right = token.findall(pair.sub(cs_base, other))
    if len(left) != len(right):
        raise ValueError("lowered DOS code changes shape at a different load address")
    for idx, (x, y) in enumerate(zip(left, right, strict=True)):
        if x == y:
            continue
        if re.fullmatch(r"[LX][0-9a-f]{8}(_[0-9]+)?", x):
            expected = (int(x[1:9], 16) + (delta << 16)) & 0xFFFFFFFF
            if y == f"{x[0]}{expected:08x}{x[9:]}":
                continue
        if re.fullmatch(r"0x[0-9a-f]+u", x):
            n = int(x[:-1], 16)
            if n in words and y == f"0x{(n + delta) & 65535:x}u":
                left[idx] = f"((u16)({x} + RS))"
                continue
        raise ValueError(f"unresolved DOS code relocation: {x} to {y}")
    return "".join(left)


def shadow_pairs(code):
    pairs = []
    for key, body in re.findall(
        r"^L([0-9a-f]{8}): \{(.*?)^\}", code, re.MULTILINE | re.DOTALL
    ):
        if "NATIVE_STI(" not in body and "s->sel[2] =" not in body:
            continue
        inside = re.search(r"goto L([0-9a-f]{8});\s*$", body)
        outside = re.search(r"CHAIN\(0x([0-9a-f]+), \d+, \d+\);\s*$", body)
        if inside:
            target = int(inside[1], 16)
        elif outside:
            target = int(key[:4], 16) << 16 | int(outside[1], 16)
        else:
            raise ValueError(f"unresolved interrupt shadow at {key}")
        pairs.append((int(key, 16), target))
    return pairs


def lower(args, work, loaded, additional_entries, limit):
    image, lo, entry, fixups = loaded
    first = generate(
        args, work / "discover", image, lo, [entry, *additional_entries], 0, fixups
    )
    config = (work / "discover/aot_cfg.h").read_text()
    if (
        "s->sel[1] =" in first
        and "#define AOT_SEGMENTED_EXITS 1" not in config.splitlines()
    ):
        raise ValueError(
            "far control transfer requires rebuilding qgen with qgen/build.sh"
        )
    if fixups:
        exits = re.search(r"^#define AOT_RELOC_EXITS (\d+)$", config, re.MULTILINE)
        if not exits:
            raise ValueError(
                "DOS code relocations require rebuilding qgen with qgen/build.sh"
            )
        if int(exits[1]):
            print(
                f"{exits[1]} instruction addresses require interpreted DOS relocation"
            )
    keys = [int(s, 16) for s in re.findall(r"^L([0-9a-f]{8}):", first, re.MULTILINE)]
    if not keys:
        raise ValueError("no DOS blocks discovered from entry")
    starts = [(key >> 16, key & 65535) for key in keys]
    shadows = shadow_pairs(first)
    continuations = {(target >> 16, target & 65535) for _, target in shadows}
    if len(starts) > 1024:
        layout = work / "layout"
        generate(args, layout, image, lo, starts, 0, fixups, continuations)
        block_entries, ranges = tables(layout, lo, len(image), 0, limit=65536)
        previous_cs, previous_end = None, None
        for key, fn, label in sorted(block_entries):
            cs, ip = key >> 16, key & 65535
            start, end = ranges[fn]
            if cs == previous_cs and start == previous_end:
                continuations.add((cs, ip))
            previous_cs, previous_end = cs, end
    delta = 0x1900
    code = generate(args, work / "code", image, lo, starts, 0, fixups, continuations)
    other = generate(
        args, work / "other", image, lo, starts, delta, fixups, continuations
    )
    words = {struct.unpack_from("<H", image, off)[0] for off in fixups}
    code = relocate_code(code, other, delta, words)
    entries, bounds = tables(work / "code", lo, len(image), 0, limit)
    if (entries, bounds) != tables(work / "other", lo, len(image), delta, limit):
        raise ValueError("DOS block boundaries depend on the load address")
    functions = {key: fn for key, fn, label in entries}
    if not functions.keys() >= set(keys):
        raise ValueError("discovered DOS blocks missing from dispatch")
    if any(k not in functions or functions[k] != functions.get(n) for k, n in shadows):
        raise ValueError("interrupt shadow split by a native return")
    protected = {byte for off in fixups for byte in (off, off + 1)}
    signature = next(
        (
            i
            for i, (start, end) in enumerate(bounds)
            if end - start >= 16
            and len(set(image[start : start + 16])) > 5
            and protected.isdisjoint(range(start, start + 16))
        ),
        None,
    )
    if signature is None:
        raise ValueError("no translated block spans a usable 16-byte signature")
    return code, entries, bounds, signature


def emit(args, work, runtime, loaded, additional_entries=()):
    code, entries, bounds, signature = lower(
        args, work, loaded, additional_entries, 1024
    )
    config = (work / "code/aot_cfg.h").read_text()
    return write_unit(work, runtime, loaded, code, entries, bounds, signature, config)


def write_unit(
    work, runtime, loaded, code, entries, bounds, signature, config, signature_cs=None
):
    image, lo, entry, fixups = loaded
    slots = 1 << (max(4, 2 * len(entries)) - 1).bit_length()
    if slots > 1 << 18:
        raise ValueError("dispatch table exceeds module format")
    shift = 32 - (slots.bit_length() - 1)
    h = ["{0}"] * slots
    for key, fn, label in entries:
        pos = ((key * 0x9E3779B1) & 0xFFFFFFFF) >> shift
        while h[pos] != "{0}":
            pos = (pos + 1) % slots
        h[pos] = f"{{{key},{fn},{label}}}"
    (work / "aot_cfg.h").write_text(
        config + f"#define AOT_HASH_N {slots}\n#define AOT_HASH_SHIFT {shift}\n"
        f"#define AOT_SIGNATURE {signature}\n#define AOT_ENTRY_CS {entry[0]}\n"
    )
    shutil.copyfile(runtime / "aot_gen.h", work / "aot_gen.h")
    shutil.copyfile(runtime / "aot_rt.c", work / "aot_rt.c")
    (work / "aot_cold0.c").write_text(
        '#include "aot_gen.h"\n'
        "static int touches_code(u32 address, u32 n, AotState *s) {\n"
        "    u32 start = address - s->code_lo + AOT_LO;\n"
        "    if (!aot_store_overlaps(address, n, s->code_lo, s->code_n)) return 0;\n"
        "    for (u32 i = 0; i < AOT_FUNCS; i++)\n"
        "        if (aot_store_overlaps(start, n, aot_range[i].lo, aot_range[i].hi - aot_range[i].lo)) return 1;\n"
        "    return 0;\n"
        "}\n"
        "static int rep_touches_code(AotState *s, u32 base, u32 di, u32 n, u32 size) {\n"
        "    u32 bytes = n * size, start = di;\n"
        "    if (di + size > 65536 || (s->df < 0 && bytes - size > di) || (s->df >= 0 && di + bytes > 65536))\n"
        "        return aot_code_store(s, s->code_lo, 1);\n"
        "    if (s->df < 0) start -= bytes - size;\n"
        "    return touches_code(base + start, bytes, s) && aot_code_store(s, base + start, bytes);\n"
        "}\n#undef AOT_REP_STORE\n#define AOT_REP_STORE rep_touches_code\n#undef AOT_SMC\n"
        "#undef COUNT\n#define COUNT(n) ((void)0)\n"
        "#undef FIP\n#define FIP(ip,cc) (fip_ = (ip), fcc_ = (cc), steps--, AOT_NI(1))\n"
        "#define AOT_SMC(a,n) do { if (touches_code(a,n,s) && aot_code_store(s,a,n)) "
        "{ steps++; AOT_NI(-1); goto smc; } } while (0)\n" + code
    )

    def array(name, values):
        return name + "[]={" + ",".join(map(str, values)) + "};\n"

    segments = [None] * len(bounds)
    segments[signature] = signature_cs
    for key, fn, label in entries:
        if segments[fn] not in (None, key >> 16):
            raise ValueError("multiple code segments for one native block")
        segments[fn] = key >> 16
    if None in segments:
        raise ValueError("missing code segment for native block")
    (work / "aot_tab.c").write_text(
        '#include "aot_gen.h"\n'
        + array("const AotEntry aot_hash", h)
        + array("AotFn *const aot_fn", (f"aot_f{i}" for i in range(len(bounds))))
        + array(
            "const AotRange aot_range", (f"{{{lo + a},{lo + b}}}" for a, b in bounds)
        )
        + array("const u16 aot_segs", segments)
        + array("const u32 aot_reloc", [*sorted(fixups), 0x7FFFFFFF])
        + array("const u8 aot_image", image)
    )
    return len(entries)
