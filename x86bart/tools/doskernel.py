import re
import shutil
import subprocess

import dos622
import dosblocks


def guard_memory_accesses(body, ip):
    segments = {}
    out = []
    for line in body.splitlines():
        checks = []
        for m in re.finditer(r"\b(?:LDW?|ST)(8|16|32)\((t\d+|\w+_base)", line):
            size = int(m[1]) // 8
            var = m[2]
            if var.endswith("_base"):
                if line[m.end() :].startswith(" + (sp & 0xffff)"):
                    checks.append(
                        f"if ((sp & 0xffffu) > {65536 - size}u) INTERP(0x{ip:x});"
                    )
                continue
            if var not in segments:
                return None
            checks.append(
                f"if ((u32)({var}-{segments[var]}) > {65536 - size}u) INTERP(0x{ip:x});"
            )
        if checks and "{" in line:
            return None
        out.extend(checks)
        out.append(line)
        assign = re.match(r"\s*(t\d+) = (.*);$", line)
        if assign:
            dst, expr = assign.groups()
            terms = expr.split(" + ")
            implied = [
                segments.get(t, t if t.endswith("_base") else None) for t in terms
            ]
            known = [seg for seg in implied if seg]
            if len(known) == 1 and len(terms) <= 2:
                segments[dst] = known[0]
            else:
                segments.pop(dst, None)
        if re.search(r"^\s*X\w+:", line):
            segments.clear()
    return "\n".join(out) + "\n"


def lower_sites(code, seg, instructions):
    out = {}
    for m in re.finditer(
        r"^L" + seg + r"([a-f0-9]{4}): \{\n(.*?)^\}\n", code, re.MULTILINE | re.DOTALL
    ):
        body = m[2]
        ip = int(m[1], 16)
        body = re.sub(r"goto L" + seg + r"([0-9a-f]{4});", r"JUMP_OUT(0x\1);", body)
        body = re.sub(r"(CHAIN|BACK)\((0x[0-9a-f]+),[^;]+\);", r"JUMP_OUT(\2);", body)
        body = body.replace("X" + seg, "X")
        if "s->sel[2] =" in body:
            body = re.sub(
                r"    (t[0-9]+) = s->ignored;\n    \1 = \1 \| 0x8u;\n    s->ignored = \1;\n",
                "",
                body,
            )
        if ip not in instructions:
            continue
        raw, assembly = instructions[ip]
        op = assembly.split()[0]
        if op in (
            "or",
            "xor",
            "and",
            "test",
            "shr",
            "shl",
            "sal",
            "sar",
            "shld",
            "shrd",
        ):
            tidy = "cc_src = (cc_all(cc_dst,cc_src,cc_src2,cc_op) & ~16u) | (s->cc_src & 16u); cc_op=OP_EFLAGS; "
            body = body.replace("JUMP_OUT(", tidy + "JUMP_OUT(")
        if op == "mul" and assembly.split()[1] in (
            "al",
            "bl",
            "cl",
            "dl",
            "ah",
            "bh",
            "ch",
            "dh",
        ):
            tidy = "cc_src = (cc_all(cc_dst,cc_src,cc_src2,cc_op) & (CF_|PF_|OF_)) | ((eax&65535u)==0 ? ZF_:0) | ((eax&32768u) ? SF_:0); cc_op=OP_EFLAGS; "
            body = body.replace("JUMP_OUT(", tidy + "JUMP_OUT(")
        special = any(
            x in body
            for x in (
                "NATIVE_POPF(",
                "NATIVE_IRET();",
                "NATIVE_INT(",
                "NATIVE_STI(",
                "REP_",
            )
        )
        if (
            (not special and ("COUNT(1);" not in body or body.count("FIP(") != 1))
            or ("INTERP(" in body and "div" not in op)
            or "goto L" in body
            or "s->ignored" in body
            or assembly.startswith("mov cs,")
            or op in ("lock", "a32", "hlt")
        ):
            continue
        prefixes = []
        for byte in raw:
            if byte not in (
                0x26,
                0x2E,
                0x36,
                0x3E,
                0x64,
                0x65,
                0x66,
                0x67,
                0xF0,
                0xF2,
                0xF3,
            ):
                break
            prefixes.append(byte)
        if 0x67 in prefixes or 0xF0 in prefixes:
            continue
        guard = guard_memory_accesses(body, ip)
        if guard is not None:
            out[ip] = guard
    return out


def decode_image(image, origin):
    listing = subprocess.check_output(
        ["ndisasm", "-b", "16", "-o", str(origin), "-"], input=image
    ).decode()
    instructions = {}
    ip = None
    for line in listing.splitlines():
        decoded = re.fullmatch(r"([A-F0-9]{8})\s+([A-F0-9]+)\s+(.*)", line)
        if decoded:
            ip = int(decoded[1], 16)
            raw = bytes.fromhex(decoded[2])
            instructions[ip] = (raw, decoded[3])
        elif ip is not None and (
            continuation := re.fullmatch(r"\s+-([A-F0-9]+)", line)
        ):
            raw, assembly = instructions[ip]
            instructions[ip] = (raw + bytes.fromhex(continuation[1]), assembly)
        else:
            raise ValueError("unrecognized disassembly line")
    offset = 0
    for ip, (raw, assembly) in instructions.items():
        if (
            ip != origin + offset
            or not 1 <= len(raw) <= 15
            or image[offset : offset + len(raw)] != raw
        ):
            raise ValueError("invalid disassembly extent")
        offset += len(raw)
    if offset != len(image):
        raise ValueError("incomplete disassembly")
    return instructions


def emit(args, work, runtime, segment):
    image, origin, sig = dos622.layout(args.input.read_bytes())
    lo = segment * 16 + origin
    instructions = decode_image(image, origin)
    starts = {(segment, ip) for ip in instructions}
    code = dosblocks.generate(args, work / "code", image, lo, starts, 0, (), starts)
    other = dosblocks.generate(
        args, work / "other", image, lo, starts, 0x1900, (), starts
    )
    primary = lower_sites(code, f"{segment:04x}", instructions)
    relocated = lower_sites(other, f"{segment + 0x1900:04x}", instructions)
    known = sorted(ip for ip, body in primary.items() if relocated.get(ip) == body)
    size = 64
    function_count = (len(known) + size - 1) // size + 1
    slots = 1 << (2 * len(known) - 1).bit_length()
    shift = 32 - (slots.bit_length() - 1)
    if not known or slots > (1 << 18) or function_count > 1024:
        raise ValueError("kernel exceeds the module dispatch format")
    h = ["{0}"] * slots
    func = ["empty"]
    ranges = [(lo + sig, lo + sig + 32)]
    src = [
        '#define AOT_LOG 1\n#define AOT_NO_SMCCHECK 1\n#include "aot_gen.h"\n'
        + (runtime / "kernel-gen.h").read_text()
    ]
    for index in range(0, len(known), size):
        group = known[index : index + size]
        f = index // size + 1
        func.append("blk" + str(f))
        ranges.append(
            (
                lo + group[0] - origin,
                lo + group[-1] - origin + len(instructions[group[-1]][0]),
            )
        )
        src.append(
            f"u32 blk{f}(AotState *s,u32 entry) {{ LOAD(); switch(entry & 0x7ff) {{"
        )
        for k, ip in enumerate(group):
            key = (segment << 16) | ip
            pos = (key * 0x9E3779B1 & 0xFFFFFFFF) >> shift
            while h[pos] != "{0}":
                pos = (pos + 1) % slots
            shadow = "NATIVE_STI(" in primary[ip] or "s->sel[2] =" in primary[ip]
            label = k | (0x800 if shadow else 0) | (len(instructions[ip][0]) << 12)
            h[pos] = f"{{{key},{f},{label}}}"
            src.append(f" case {k}: {{\n{primary[ip]}\n}}")
        src.append("default: return AOT_INTERP; } STORE(); }")
    src.append("u32 empty(AotState *s,u32 e){ return AOT_INTERP; }")
    (work / "aot_cold0.c").write_text("\n".join(src))
    for file in ("aot_gen.h", "aot_rt.c"):
        shutil.copyfile(runtime / file, work / file)
    (work / "aot_cfg.h").write_text(
        f"#define AOT_LO {lo}\n#define AOT_HI {lo + len(image)}\n#define AOT_FUNCS {function_count}\n#define AOT_HASH_N {slots}\n#define AOT_HASH_SHIFT {shift}\n#define AOT_SIGNATURE 0\n#define AOT_MODE 6\n"
    )

    def arr(name, x):
        return name + "[]={" + ",".join(map(str, x)) + "};\n"

    (work / "aot_tab.c").write_text(
        '#include "aot_gen.h"\n'
        + "".join(f"extern AotFn {q};\n" for q in func)
        + arr("const AotEntry aot_hash", h)
        + arr("AotFn *const aot_fn", func)
        + arr("const AotRange aot_range", [f"{{{s},{e}}}" for s, e in ranges])
        + arr("const u16 aot_segs", [segment] * function_count)
        + arr("const u32 aot_reloc", [0x7FFFFFFF])
        + arr("const u8 aot_image", image)
    )
    return len(known)
