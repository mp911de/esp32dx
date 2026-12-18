import struct
from itertools import chain


def entry_points(data):
    if not 18 <= len(data) <= 65536 or data[:4] != b"\xff" * 4:
        raise ValueError("expected a single flat DOS device header")
    roots = struct.unpack_from("<HH", data, 6)
    if any(ip < 10 or ip >= len(data) for ip in roots):
        raise ValueError("DOS driver entry outside the image")
    return roots


def memory_operation(data, ip):
    pos = ip
    segment = {0x26: 0, 0x2E: 1, 0x36: 2, 0x3E: 3}.get(data[pos])
    pos += segment is not None
    if pos + 2 > len(data):
        return None
    op, modrm = data[pos : pos + 2]
    pos += 2
    mode, reg, rm = modrm >> 6, (modrm >> 3) & 7, modrm & 7
    if mode == 3 or op not in (0x89, 0x8C, 0xC4, 0xC5, 0xC7, 0x80, 0x81, 0x83):
        return None
    if op in (0x80, 0x81, 0x83) and reg not in (1, 7):
        return None
    if (op == 0xC7 and reg) or (op == 0x8C and reg >= 6):
        return None
    base_regs = ((3, 6), (3, 7), (5, 6), (5, 7), (6,), (7,), (5,), (3,))[rm]
    direct = mode == 0 and rm == 6
    if direct:
        base_regs = ()
    if segment is None:
        segment = 2 if 5 in base_regs else 3
    dsize = 2 if direct or mode == 2 else mode
    if pos + dsize > len(data):
        return None
    disp = int.from_bytes(data[pos : pos + dsize], "little", signed=not direct)
    pos += dsize
    size = 1 if op == 0x80 else 4 if op in (0xC4, 0xC5) else 2
    expr = "+".join([*(f"s->r[{r}]" for r in base_regs), f"({disp})"])
    lines = [
        f"u32 off=(u16)({expr}), addr=s->base[{segment}]+off;",
        f"if (off>65536-{size} || addr>AOT_RAM-{size}) return AOT_INTERP;",
    ]
    if op in (0x89, 0x8C):
        value = f"s->sel[{reg}]" if op == 0x8C else f"s->r[{reg}]"
        lines += [f"w16(s->mem+addr,{value});"]
    elif op in (0xC4, 0xC5):
        dest = 0 if op == 0xC4 else 3
        lines += [
            f"s->r[{reg}]=(s->r[{reg}]&~65535u)|p16(s->mem+addr);",
            f"s->sel[{dest}]=p16(s->mem+addr+2); s->base[{dest}]=s->sel[{dest}]*16u;",
        ]
    else:
        imm_size = 1 if op in (0x80, 0x83) else 2
        if pos + imm_size > len(data):
            return None
        imm = int.from_bytes(
            data[pos : pos + imm_size], "little", signed=op == 0x83
        ) & (255 if size == 1 else 65535)
        pos += imm_size
        if op == 0xC7:
            lines += [f"w16(s->mem+addr,{imm});"]
        else:
            load = "s->mem[addr]" if size == 1 else "p16(s->mem+addr)"
            if reg == 7:
                lines += [
                    f"u32 value={load}-{imm}u;",
                    f"s->cc_src=aot_cc_inline(value,{imm},0,OP_SUB+{size - 1},1);",
                ]
            else:
                lines += [
                    f"u32 value={load}|{imm}u;",
                    "s->mem[addr]=(u8)value;"
                    if size == 1
                    else "w16(s->mem+addr,value);",
                    f"s->cc_src=(s->cc_src&AF_)|aot_cc_inline(value,0,0,OP_LOGIC+{size - 1},1);",
                ]
    return pos - ip, lines


def branch(data, ip):
    if data[ip] not in (0x74, 0x75, 0xEB, 0xE9):
        return None
    size = 3 if data[ip] == 0xE9 else 2
    if ip + size > len(data):
        return None
    target = (
        ip + size + int.from_bytes(data[ip + 1 : ip + size], "little", signed=True)
    ) & 65535
    return size, target


def instruction(data, ip):
    op = data[ip]
    if op == 0xCB:
        return 1, [
            "u32 sp=(u16)s->r[4], addr=s->base[2]+sp;",
            "if (sp>65532 || addr>AOT_RAM-4) return AOT_INTERP;",
            "u32 cs=p16(s->mem+addr+2);",
            "s->eip=p16(s->mem+addr); s->sel[1]=cs; s->base[1]=cs*16;",
            "s->r[4]=(s->r[4]&~65535u)|(u16)(sp+4);",
        ]
    if 0x50 <= op <= 0x57 or op in (6, 14, 22, 30):
        value = f"s->r[{op - 0x50}]" if op >= 0x50 else f"s->sel[{op // 8}]"
        return 1, [
            "u32 sp=(u16)(s->r[4]-2), addr=s->base[2]+sp;",
            "if (sp==65535 || addr>AOT_RAM-2) return AOT_INTERP;",
            f"w16(s->mem+addr,{value});",
            "s->r[4]=(s->r[4]&~65535u)|sp;",
        ]
    if 0x58 <= op <= 0x5F or op in (7, 31):
        lines = [
            "u32 sp=(u16)s->r[4], addr=s->base[2]+sp;",
            "if (sp==65535 || addr>AOT_RAM-2) return AOT_INTERP;",
            "u32 v=p16(s->mem+addr);",
            "s->r[4]=(s->r[4]&~65535u)|(u16)(sp+2);",
        ]
        if op >= 0x58:
            reg = op - 0x58
            lines.append(f"s->r[{reg}]=(s->r[{reg}]&~65535u)|v;")
        else:
            seg = 0 if op == 7 else 3
            lines.append(f"s->sel[{seg}]=v; s->base[{seg}]=v*16u;")
        return 1, lines
    jump = branch(data, ip)
    if jump is not None:
        size, target = jump
        if op in (0x74, 0x75):
            test = "!=" if op == 0x74 else "=="
            return size, [
                f"s->eip=((s->cc_src&ZF_) {test} 0) ? {target} : {(ip + size) & 65535};"
            ]
        return size, [f"s->eip={target};"]
    return memory_operation(data, ip)


def emit(work, data, base, fixups=()):
    roots = entry_points(data)
    relocated = {byte for start in fixups for byte in (start, start + 1)}
    if not relocated.isdisjoint(range(10)):
        raise ValueError("relocated DOS driver header")
    sites = {}
    pending = list(roots)
    while pending:
        ip = pending.pop()
        while ip < len(data) and ip not in sites:
            ins = instruction(data, ip)
            if ins is None or (data[ip] != 0xCB and ip + ins[0] >= 65536):
                break
            if not relocated.isdisjoint(range(ip, ip + ins[0])):
                break
            sites[ip] = ins
            if len(sites) > 1023:
                raise ValueError("DOS driver exceeds module dispatch capacity")
            jump = branch(data, ip)
            if jump is not None:
                pending.append(jump[1])
            if data[ip] in (0xCB, 0xE9, 0xEB):
                break
            ip += ins[0]
    if not sites:
        raise ValueError("no supported strategy or interrupt entry instructions")
    lo = base * 16
    anchor = next(
        (
            i
            for i in chain(roots, range(18, len(data) - 15))
            if i + 16 <= len(data)
            and len(set(data[i : i + 16])) >= 10
            and relocated.isdisjoint(range(i, i + 16))
        ),
        None,
    )
    if anchor is None:
        raise ValueError("DOS driver lacks an identity anchor")
    slots = max(4, 1 << (len(sites) * 2 - 1).bit_length())
    shift = 32 - (slots.bit_length() - 1)
    cfg = {
        "LO": lo,
        "HI": lo + len(data),
        "FUNCS": len(sites) + 1,
        "HASH_N": slots,
        "HASH_SHIFT": shift,
        "SIGNATURE": 0,
        "MODE": 4,
    }
    (work / "aot_cfg.h").write_text(
        "".join(f"#define AOT_{k} {v}\n" for k, v in cfg.items())
    )
    table = ["{0}"] * slots
    ranges = [f"{{{lo + anchor},{lo + anchor + 16}}}"]
    body = [
        '#include "aot_gen.h"',
        "static inline u32 p16(const u8 *p) { return p[0]|((u32)p[1]<<8); }",
        "static inline void w16(u8 *p,u32 v) { p[0]=v; p[1]=v>>8; }",
        "u32 driver(AotState *s,u32 entry) {",
        "    if (s->cc_op!=OP_EFLAGS || s->next!=0x44525634u || s->steps<=0 || s->eip!=entry) return AOT_INTERP;",
        "    switch(entry) {",
    ]
    for index, (ip, (size, operations)) in enumerate(sorted(sites.items()), 1):
        key = base << 16 | ip
        slot = (key * 0x9E3779B1 & 0xFFFFFFFF) >> shift
        while table[slot] != "{0}":
            slot = (slot + 1) % slots
        table[slot] = f"{{{key}u,{index},{ip}}}"
        ranges.append(f"{{{lo + ip},{lo + ip + size}}}")
        guard = " || ".join(
            f"p[{n}]!={byte}" for n, byte in enumerate(data[ip : ip + size])
        )
        body += [
            f"    case {ip}: {{",
            f"        if (s->base[1]>AOT_RAM-{ip + size}) return AOT_INTERP;",
            f"        const u8 *p=s->mem+s->base[1]+{ip};",
            f"        if ({guard}) return AOT_INTERP;",
        ]
        body += ["        " + op for op in operations]
        if data[ip] != 0xCB and branch(data, ip) is None:
            body.append(f"        s->eip={(ip + size) & 65535};")
        body += ["        s->steps--; return AOT_LEAVE;", "    }"]
    body += ["    default: return AOT_INTERP;", "    }", "}"]
    (work / "aot_cold0.c").write_text("\n".join(body) + "\n")
    arrays = [
        ("AotEntry aot_hash", table),
        ("AotRange aot_range", ranges),
        ("u16 aot_segs", [str(base)] * len(ranges)),
        ("u32 aot_reloc", [*map(str, fixups), "0x7fffffffu"]),
        (
            "u8 aot_image",
            [",".join(map(str, data[i : i + 32])) for i in range(0, len(data), 32)],
        ),
    ]
    (work / "aot_tab.c").write_text(
        '#include "aot_gen.h"\nextern AotFn driver;\n'
        + "".join(
            f"const {decl}[]={{\n" + ",\n".join(items) + "\n};\n"
            for decl, items in arrays
        )
        + "AotFn *const aot_fn[]={"
        + ",".join(["driver"] * len(ranges))
        + "};\n"
    )
    return len(sites)
