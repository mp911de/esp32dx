import struct


def code_segment(
    data, ordinal, *, word_operands=None, os_fixups=None, internal_targets=None
):
    def word(buf, offset):
        return struct.unpack_from("<H", buf, offset)[0]

    ne = struct.unpack_from("<I", data, 60)[0]
    if (
        data[:2] != b"MZ"
        or data[ne : ne + 2] != b"NE"
        or not 1 <= ordinal <= word(data, ne + 28)
    ):
        raise ValueError("expected an NE code segment ordinal")
    entry = ne + word(data, ne + 34) + 8 * (ordinal - 1)
    sector, count, flags, allocation = struct.unpack_from("<4H", data, entry)
    if flags & (1 | 8 | 0x2000) or not sector:
        raise ValueError("expected a stored, uniterated 16-bit code segment")
    shift = word(data, ne + 50)
    if shift > 31:
        raise ValueError("invalid NE sector shift")
    start = sector << shift
    count = count or 65536
    image = data[start : start + count]
    if len(image) != count:
        raise ValueError("truncated NE segment")
    fixups = set()
    if flags & 0x100:
        loaded = image.ljust(allocation or 65536, b"\0")
        at = start + count
        records = word(data, at)
        if at + 2 + 8 * records > len(data):
            raise ValueError("truncated NE fixup table")
        for i in range(records):
            kind, attributes, pos = struct.unpack_from("<BBH", data, at + 2 + 8 * i)
            if attributes & 3 == 3:
                subtype, reserved = struct.unpack_from("<HH", data, at + 6 + 8 * i)
                if attributes != 7 or kind != 5 or reserved or subtype not in range(1, 7):
                    raise ValueError("unsupported NE operating-system fixup")
                width = 3 if subtype < 5 else 2
                locations = range(pos, pos + width)
                if pos + width > count or not fixups.isdisjoint(locations):
                    raise ValueError("invalid operating-system fixup extent")
                fixups.update(locations)
                if os_fixups is not None:
                    os_fixups[pos] = subtype
                continue
            if kind == 0 and not attributes & 4:
                raise ValueError("unsupported chained NE byte fixup")
            width = {0: 1, 2: 2, 3: 4, 5: 2}.get(kind)
            if width is None:
                raise ValueError(f"unsupported NE fixup {kind}")
            target = (
                struct.unpack_from("<HH", data, at + 6 + 8 * i)
                if internal_targets is not None and not attributes and kind in (2, 3)
                else None
            )
            while pos != 65535:
                locations = range(pos, pos + width)
                if pos + width > len(loaded) or not fixups.isdisjoint(locations):
                    raise ValueError("invalid NE fixup chain")
                fixups.update(locations)
                if word_operands is not None and kind in (2, 5):
                    word_operands.add(pos)
                if target is not None:
                    internal_targets[pos] = kind, target
                if attributes & 4:
                    break
                pos = word(loaded, pos)
    return image, fixups


def witnesses(image, fixups):
    def usable(p):
        return fixups.isdisjoint(range(p, p + 16)) and len(set(image[p : p + 16])) >= 11

    anchors = []
    for i in range(3):
        start, end = i * len(image) // 3, (i + 1) * len(image) // 3
        anchor = next((p for p in range(start, end - 15) if usable(p)), None)
        if anchor is None:
            break
        anchors.append(anchor)
    if len(anchors) == 3:
        return anchors
    anchors = []
    for p in range(len(image) - 15):
        if (not anchors or p >= anchors[-1] + 16) and usable(p):
            anchors.append(p)
            if len(anchors) == 3:
                return anchors
    raise ValueError("segment lacks three relocation-free identity anchors")


def loader_mov_ax(image, entries, fixups):
    return {
        ip
        for ip in entries
        if image[ip : ip + 3] in (b"\x8c\xd8\x90", b"\x1e\x58\x90")
        and fixups.isdisjoint(range(ip, ip + 3))
    }


def native_step(image, fixups, word_operands, name, *, loader_moves=()):
    body = [
        '#include "aot_gen.h"',
        f"u32 {name}(AotState *s, u32 entry)",
        "{",
        "    if (entry!=0x4e45u || s->steps<1) return AOT_INTERP;",
        "    switch (s->eip) {",
    ]
    sites = 0
    for ip, op in enumerate(image):
        loader_move = ip in loader_moves
        if loader_move:
            op = 0xB8
        if 0xB8 <= op <= 0xBF:
            size = 3
        elif 0x91 <= op <= 0x99:
            size = 1
        else:
            continue
        relocated = loader_move or (size == 3 and ip + 1 in word_operands)
        fixed = 1 if relocated else size
        if ip + size > len(image) or not fixups.isdisjoint(range(ip, ip + fixed)):
            continue
        reg = op & 7
        checks = [f"s->mem[0]!={op}"]
        checks.extend(f"s->mem[{i}]!={image[ip + i]}" for i in range(1, fixed))
        guard = " || ".join(checks)
        body.extend([f"    case {ip}: {{", f"        if ({guard}) return AOT_INTERP;"])
        if size == 3:
            value = (
                "(s->mem[1] | (u32)s->mem[2] << 8)"
                if relocated
                else int.from_bytes(image[ip + 1 : ip + 3], "little")
            )
            body.append(f"        s->r[{reg}]=(s->r[{reg}]&~65535u)|{value};")
        elif op == 0x98:
            body.append("        s->r[0]=(s->r[0]&~65535u)|(u16)(s16)(s8)s->r[0];")
        elif op == 0x99:
            body.append(
                "        s->r[2]=(s->r[2]&~65535u)|((s->r[0]&0x8000)?65535u:0);"
            )
        else:
            body.extend(
                [
                    "        u32 ax=s->r[0];",
                    f"        s->r[0]=(ax&~65535u)|(s->r[{reg}]&65535u);",
                    f"        s->r[{reg}]=(s->r[{reg}]&~65535u)|(ax&65535u);",
                ]
            )
        body.extend(
            [f"        s->eip={(ip + size) & 65535};", "        break;", "    }"]
        )
        sites += 1
    if not sites:
        raise ValueError("no eligible NE instruction sites")
    body.extend(
        [
            "    default: return AOT_INTERP;",
            "    }",
            "    s->steps--;",
            "    return AOT_LEAVE;",
            "}",
        ]
    )
    return "\n".join(body) + "\n", sites


def emit(work, data, ordinal, base):
    word_operands = set()
    image, fixups = code_segment(data, ordinal, word_operands=word_operands)
    lo = base * 16
    anchors = witnesses(image, fixups)
    (work / "aot_cfg.h").write_text(
        f"#define AOT_LO {lo}\n#define AOT_HI {lo + len(image)}\n#define AOT_FUNCS 1\n"
        "#define AOT_HASH_N 4\n#define AOT_HASH_SHIFT 30\n#define AOT_SIGNATURE 0\n"
        "#define AOT_MODE 2\n"
        + "".join(f"#define AOT_ANCHOR{i} {pos}\n" for i, pos in enumerate(anchors))
        + "u32 ne_step(AotState *,u32);\n"
    )
    cells = ",\n".join(
        ",".join(map(str, image[p : p + 32])) for p in range(0, len(image), 32)
    )
    (work / "aot_tab.c").write_text(
        '#include "aot_gen.h"\n'
        + f"const u8 aot_image[]={{\n{cells}\n}};\n"
        + f"const AotRange aot_range[]={{{{{lo + anchors[0]},{lo + anchors[0] + 16}}}}};\n"
        + f"const u16 aot_segs[]={{{base}}};\n"
        + "const u32 aot_reloc[]={0x7fffffffu};\n"
        + "const AotEntry aot_hash[4]={0};\nAotFn *const aot_fn[]={ne_step};\n"
    )
    body, sites = native_step(image, fixups, word_operands, "ne_step")
    (work / "aot_cold0.c").write_text(body)
    return sites
