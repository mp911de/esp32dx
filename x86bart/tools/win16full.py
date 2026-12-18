import argparse
import os
import re
import struct
import subprocess
import tempfile
from pathlib import Path

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils
from ne_roots import Disassembly, discover, entry_table, near_successors
from win16 import code_segment, loader_mov_ax, witnesses

regs = ["ax", "cx", "dx", "bx", "sp", "bp", "si", "di"]
segs = ["es", "cs", "ss", "ds", "fs", "gs"]
byte_regs = ["al", "cl", "dl", "bl", "ah", "ch", "dh", "bh"]


def num(t):
    return int(t, 0)


def addr(arg, seg):
    arg = arg.removeprefix("word ").removeprefix("byte ")
    m = re.fullmatch(r"\[(?:(cs|ds|ss|es|fs|gs):)?(dword )?([^\]]+)\]", arg)
    if not m:
        raise ValueError("unsupported effective address " + arg)
    explicit, wide, expr = m.groups()
    reg16 = r"(?:bx|bp|si|di)"
    reg32 = r"e(?:ax|cx|dx|bx|sp|bp|si|di)"
    number = r"(?:0x[0-9a-f]+|[0-9]+)"
    if wide or re.search(rf"\b{reg32}\b", expr):
        term = rf"(?:{reg32}(?:\*[1248])?|{number})"
        if not re.fullmatch(rf"{term}(?:[+-]{term})*", expr):
            raise ValueError("unsupported 32-bit effective address " + arg)
        expr = re.sub(reg32, lambda x: f"s->r[{regs.index(x[0][1:])}]", expr)
        return segs.index(explicit) if explicit else seg, f"(uint32_t)({expr})"
    term = rf"(?:{reg16}|{number})"
    if not re.fullmatch(rf"{term}(?:[+-]{term})*", expr):
        raise ValueError("unsupported 16-bit effective address " + arg)
    if explicit:
        seg = segs.index(explicit)
    elif "bp" in expr:
        seg = 2
    expr = re.sub(reg16, lambda x: f"R({regs.index(x[0])})", expr)
    return seg, f"(uint16_t)({expr})"


def source(arg, code, seg=3, width=2):
    arg = arg.removeprefix("word ").removeprefix("byte ")
    if "[" in arg:
        sr, off = addr(arg, seg)
        code.append(f"if(!s->read(s,{sr},{off},{width},&tmp))return -1;")
        return "tmp"
    if arg in regs:
        return f"R({regs.index(arg)})"
    if arg in segs:
        return f"s->seg[{segs.index(arg)}]"
    if arg in byte_regs:
        r = byte_regs.index(arg)
        return f"((R({r % 4})>>{8 * (r // 4)})&255)"
    return str(num(arg) & (255 if width == 1 else 65535))


def assign(arg, val, code, width=2):
    if arg in regs:
        code.append(f"W({regs.index(arg)},{val});")
    elif arg in byte_regs:
        r = byte_regs.index(arg)
        shift = 8 * (r // 4)
        code.append(
            f"s->r[{r % 4}]=(s->r[{r % 4}]&~{255 << shift}u)|((({val})&255)<<{shift});"
        )
    else:
        seg, off = addr(arg, 3)
        code.append(f"if(!s->write(s,{seg},{off},{width},{val}))return -1;")


def condition(opcode):
    pairs = (
        "F(11)",
        "F(0)",
        "F(6)",
        "(F(0) || F(6))",
        "F(7)",
        "F(2)",
        "(F(7) != F(11))",
        "(F(6) || F(7) != F(11))",
    )
    test = pairs[(opcode & 15) // 2]
    return f"!{test}" if opcode & 1 else test


def small(a, b=""):
    return a.startswith("byte ") or a in byte_regs or b in byte_regs


preamble = """#include "full-frame.h"
#define R(i) ((uint16_t)s->r[i])
#define F(i) ((s->flags>>(i))&1u)
#define W(i,v) (s->r[i]=(s->r[i]&0xffff0000u)|(uint16_t)(v))
static int push(NeFrame *s,N32 v){N32 n=(s->r[4]-2)&s->stackmask;if(!s->write(s,2,n,2,v))return 0;s->r[4]=(s->r[4]&~s->stackmask)|n;return 1;}
static int pop(NeFrame *s,N32 *out,N32 n){if(!s->read(s,2,s->r[4]&s->stackmask,2,out))return 0;s->r[4]=(s->r[4]&~s->stackmask)|((s->r[4]+n)&s->stackmask);return 1;}
static N32 pzs(N32 v){N32 p=v&255;p^=p>>4;return ((0x9669u>>(p&15)&1)<<2)|((!(v&65535))<<6)|((v&0x8000)>>8);}
int ne_native(NeFrame *s,const unsigned char *p,N32 available){N32 tmp=0,t=0,x=0,y=0;
switch(s->ip){"""


def emit(seen, fix, words, *, frame=1, prologues=(), loader_moves=()):
    out = [preamble]
    accepted = []
    for ip, (bs, op, args) in sorted(seen.items()):
        code = []
        end = (ip + len(bs)) & 65535
        prefixes = (0x26, 0x2E, 0x36, 0x3E, 0x64, 0x65, 0x66, 0x67, 0xF0, 0xF2, 0xF3)
        if bs[0] == 0x66 or (bs[0] in prefixes and len(bs) > 1 and bs[1] in prefixes):
            continue
        if bs[0] == 0x67:
            if len(bs) < 3 or op not in ("mov", "lea") or "[" not in args:
                continue
            seg = "ds"
            if bs[1] not in (0xA0, 0xA1, 0xA2, 0xA3):
                mod, rm = bs[2] >> 6, bs[2] & 7
                base = bs[3] & 7 if rm == 4 else rm
                if base == 4 or (base == 5 and mod != 0):
                    seg = "ss"
            args = args.replace("[", "[" + seg + ":")
        try:
            if op == "fpint":
                code.append(
                    f"s->ip={(ip + 2) & 65535};return s->transfer(s,2,{num(args)},0)?2:-1;"
                )
            elif frame == 4 and op in ("cld", "std") and len(bs) == 1:
                code.append("s->flags&=~1024u;" if op == "cld" else "s->flags|=1024u;")
            elif frame == 4 and bs == b"\x9e":
                code.append("s->flags=(s->flags&~255u)|((R(0)>>8)&0xd5)|2;")
            elif frame == 4 and bs == b"\xd7":
                code.append(
                    "if(!s->read(s,3,(R(3)+(R(0)&255))&65535,1,&tmp))return -1;"
                )
                assign("al", "tmp", code)
            elif frame == 4 and bs in (b"\x36\xa5", b"\xf3\xa4", b"\xf3\xae", b"\xad"):
                form = {b"\x36\xa5": 0, b"\xf3\xa4": 1, b"\xf3\xae": 2, b"\xad": 3}[bs]
                code.append(f"s->ip={end};return s->transfer(s,15,{form},0)?2:-1;")
            elif (
                frame == 4
                and op in ("rol", "rcl", "rcr", "shl", "shr", "sar")
                and args.split(",")[0] in byte_regs
            ):
                operand, count = args.split(",")
                n = num(count.removeprefix("byte ")) & 31
                if n < 1 or n > 8 or (op in ("rol", "rcl", "rcr") and n != 1):
                    raise ValueError(args)
                code.append(f"x={source(operand, code)};")
                val = {
                    "rol": "(x<<1)|(x>>7)",
                    "rcl": "(x<<1)|F(0)",
                    "rcr": "(x>>1)|(F(0)<<7)",
                    "shl": f"x<<{n}",
                    "shr": f"x>>{n}",
                    "sar": f"(int8_t)x>>{n}",
                }[op]
                carry = (
                    f"(x>>{8 - n})&1"
                    if op in ("shl", "rcl", "rol")
                    else f"(x>>{n - 1})&1"
                )
                overflow = {
                    "rol": "(t>>7)^y",
                    "rcl": "(t>>7)^y",
                    "rcr": "((t^(t<<1))>>7)&1",
                    "shl": "(t>>7)^y",
                    "shr": "x>>7",
                    "sar": "0",
                }[op]
                code.append(f"t=({val})&255;y={carry};")
                if op in ("rol", "rcl", "rcr"):
                    code.append(f"s->flags=(s->flags&~2049u)|y|(({overflow})<<11);")
                else:
                    code.append(
                        f"s->flags=(s->flags&~0x8c5u)|(pzs(t)&68)|(t&128)|y|(({overflow})<<11);"
                    )
                assign(operand, "t", code)
            elif frame == 4 and op in ("imul", "mul") and bs[0] in (0xF6, 0xF7):
                byte = bs[0] == 0xF6
                if byte and op != "mul":
                    raise ValueError(args)
                code.append(f"x=R(0);y={source(args, code, width=1 if byte else 2)};")
                if op == "imul":
                    code.append(
                        "y=(uint32_t)(int32_t)(int16_t)y;t=(uint32_t)((int16_t)x*(int16_t)y);s->transfer(s,7,1,y);tmp=((int32_t)t!=(int16_t)t);"
                    )
                else:
                    code.append(
                        "t=(x&255)*y;s->transfer(s,13,1,y);tmp=t>255;"
                        if byte
                        else "t=x*y;s->transfer(s,13,1,y);tmp=t>65535;"
                    )
                sign = 15 if byte else 31
                code.append(
                    f"s->flags=(s->flags&~0x8d5u)|(pzs(t)&4)|((t==0)<<6)|(((t>>{sign})&1)<<7)|(tmp?2049:0);W(0,t);"
                )
                if not byte:
                    code.append("W(2,t>>16);")
            elif (
                frame == 4
                and op in ("jmp", "call")
                and args.startswith("word far [")
                and (
                    bs[0] == 0xFF
                    or (bs[0] in (0x26, 0x2E, 0x36, 0x3E, 0x64, 0x65) and bs[1] == 0xFF)
                )
            ):
                seg, ea = addr(args.removeprefix("word far "), 3)
                code.append(
                    f"s->ip={end};return s->transfer(s,{14 if op == 'call' else 12},{seg},{ea})?2:-1;"
                )
            elif frame == 4 and bs[0] == 0xEA and len(bs) == 5 and op == "jmp":
                if not (
                    all(ip + i in fix for i in range(1, 5))
                    or ip + 3 in words
                    or not fix.intersection(range(ip, ip + 5))
                ):
                    raise ValueError("unsupported far relocation")
                code.append(
                    f"s->ip={end};return s->transfer(s,11,p[1]|p[2]<<8,p[3]|p[4]<<8)?2:-1;"
                )
            elif op == "push":
                v = (
                    "(p[1]|p[2]<<8)"
                    if bs[0] == 0x68 and ip + 1 in words
                    else source(args, code)
                )
                code.append(f"if(!push(s,{v}))return -1;")
            elif op == "pop" and args in ("ds", "es"):
                code.append(
                    f"if(!s->read(s,2,s->r[4]&s->stackmask,2,&tmp))return -1;s->ip={end};return s->transfer(s,5,{256 + segs.index(args)},tmp)?2:-1;"
                )
            elif op == "pop":
                if args not in regs and not (frame >= 3 and args.startswith("word [")):
                    raise ValueError(args)
                code.append("if(!pop(s,&tmp,2))return -1;")
                assign(args, "tmp", code)
            elif op == "mov":
                dst, src = args.split(",")
                n = 1 if small(dst, src) else 2
                v = source(src, code, width=n)
                if bs[0] == 0xC7 and ip + len(bs) - 2 in words:
                    k = len(bs) - 2
                    v = f"(p[{k}]|p[{k + 1}]<<8)"
                if 0xB8 <= bs[0] <= 0xBF and ip + 1 in words:
                    v = "(p[1]|p[2]<<8)"
                if dst in ("es", "ds"):
                    code.append(
                        f"s->ip={end};return s->transfer(s,5,{segs.index(dst)},{v})?2:-1;"
                    )
                else:
                    assign(dst, v, code, n)
            elif op == "inc" and args.startswith("word [") and frame >= 2:
                seg, ea = addr(args, 3)
                code.append(
                    f"if(!s->read(s,{seg},{ea},258,&x))return -1;t=(x+1)&65535;"
                )
                code.append(f"if(!s->write(s,{seg},{ea},258,t))return -1;")
                code.append(
                    "s->flags=(s->flags&~0x8d4u)|pzs(t)|((x^t^1)&16)|((x==32767)?2048u:0);"
                )
            elif op == "inc" and args in regs:
                reg = regs.index(args)
                code.append(f"x=R({reg});t=(x+1)&65535;")
                code.append(
                    "s->flags=(s->flags&~0x8d4u)|pzs(t)|((x^t^1)&16)|((x==32767)?2048u:0);"
                )
                assign(args, "t", code)
            elif op in ("or", "xor", "and", "test", "add", "adc", "sub", "dec", "cmp"):
                a, b = (args, "1") if op == "dec" else args.split(",")
                width = 1 if small(a, b) else 2
                mask, sign = (255, 128) if width == 1 else (65535, 32768)
                code.append(f"x={source(a, code, width=width)};")
                code.append(f"y={source(b, code, width=width)};")
                sym = {
                    "and": "&",
                    "adc": "+",
                    "or": "|",
                    "xor": "^",
                    "test": "&",
                    "add": "+",
                    "sub": "-",
                    "cmp": "-",
                    "dec": "-",
                }[op]
                code.append(
                    f"t=(x+y+(s->flags&1))&{mask};"
                    if op == "adc"
                    else f"t=(x{sym}y)&{mask};"
                )
                score = f"(pzs(t)&~128u)|((t&{sign})?128u:0)"
                if op in ("add", "adc", "sub", "cmp", "dec"):
                    carry = (
                        "(x+y>" + str(mask) + ")"
                        if op == "add"
                        else f"(x+y+(s->flags&1)>{mask})"
                        if op == "adc"
                        else "(x<y)"
                    )
                    ov = "~(x^y)" if op in ("adc", "add") else "(x^y)"
                    if op == "dec":
                        carry = "(s->flags&1)"
                    code.append(
                        f"s->flags=(s->flags&~0x8d5u)|{score}|{carry}|((x^y^t)&16)|((({ov})&(x^t)&{sign})?2048u:0);"
                    )
                else:
                    code.append(f"s->flags=(s->flags&~0x8c5u)|{score};")
                if op not in ("test", "cmp"):
                    assign(a, "t", code, width)
            elif op == "cwd" and bs == b"\x99":
                assign("dx", "((R(0)&32768)?65535:0)", code)
            elif op == "neg" and args in regs:
                code.append(f"x=R({regs.index(args)});t=(-x)&65535;")
                code.append(
                    "s->flags=(s->flags&~0x8d5u)|pzs(t)|(x!=0)|((x^t)&16)|((x==32768)?2048u:0);"
                )
                assign(args, "t", code)
            elif op in ("shl", "shr", "sar"):
                reg, count = args.split(",")
                n = num(count.removeprefix("byte ")) & 31
                if reg not in regs or not 1 <= n <= 16:
                    raise ValueError(args)
                code.append(f"x=R({regs.index(reg)});")
                expr = {
                    "shl": f"(x<<{n})&65535",
                    "shr": f"x>>{n}",
                    "sar": f"(uint16_t)((int16_t)x>>{n})",
                }[op]
                carry = f"(x>>{16 - n})&1" if op == "shl" else f"(x>>{n - 1})&1"
                overflow = {"shl": "((t>>15)^y)", "shr": "(x>>15)", "sar": "0"}[op]
                code.append(
                    f"t={expr};y={carry};s->flags=(s->flags&~0x8c5u)|pzs(t)|y|({overflow}<<11);"
                )
                assign(reg, "t", code)
            elif op == "sbb":
                dst, src = args.split(",")
                if dst not in regs or (frame != 4 and src not in regs):
                    raise ValueError(args)
                code.append(
                    f"x=R({regs.index(dst)});y={source(src, code)};tmp=F(0);t=(x-y-tmp)&65535;"
                )
                code.append(
                    "s->flags=(s->flags&~0x8d5u)|pzs(t)|(x<y+tmp)|((x^y^t)&16)|(((x^y)&(x^t)&32768)?2048u:0);"
                )
                assign(dst, "t", code)
            elif (
                op == "idiv"
                and frame >= 2
                and (args in regs or (frame == 4 and args.startswith("word [")))
            ):
                if args in regs:
                    code.append(
                        f"s->transfer(s,7,0,0);y=(uint32_t)(int32_t)(int16_t)R({regs.index(args)});"
                    )
                else:
                    seg, ea = addr(args, 3)
                    code.append(
                        f"if(!s->read(s,{seg},{ea},259,&y))return -1;y=(uint32_t)(int32_t)(int16_t)y;"
                    )
                code.append("x=(uint32_t)R(2)<<16|R(0);")
                code.append(f"s->ip={end};")
                code.append(
                    "if(!y||(x==0x80000000u && y==0xffffffffu)){s->transfer(s,7,2,0);return -1;}"
                )
                code.append(
                    "t=(uint32_t)((int32_t)x/(int32_t)y);if((int32_t)t < -32768 || (int32_t)t > 32767){s->transfer(s,7,2,0);return -1;}"
                )
                code.append("W(0,t);W(2,(int32_t)x%(int32_t)y);")
            elif op == "imul" and len(args.split(",")) == 3 and frame >= 2:
                dst, src, literal = args.split(",")
                imm = num(literal.removeprefix("byte ").removeprefix("word "))
                if dst not in regs:
                    raise ValueError(args)
                code.append(
                    f"x={source(src, code)};y=(uint32_t)(int32_t)(int16_t){imm & 65535};t=(uint32_t)((int16_t)x*(int16_t)y);"
                )
                code.append(
                    "s->transfer(s,7,1,y);tmp=((int32_t)t!=(int16_t)t);s->flags=(s->flags&~0x8d5u)|pzs(t)|(tmp?2049:0);"
                )
                assign(dst, "t", code)
            elif op in ("les", "lds") and frame >= 2:
                dst, operand = args.split(",")
                seg, ea = addr(operand, 3)
                if dst not in regs:
                    raise ValueError(args)
                binding = seg | (3 if op == "lds" else 0) << 3 | regs.index(dst) << 6
                code.append(f"s->ip={end};return s->transfer(s,8,{binding},{ea})?2:-1;")
            elif (bs == b"\xa5" or bs == b"\xf3\xa5") and frame >= 2:
                code.append(
                    f"s->ip={end};return s->transfer(s,9,{int(len(bs) == 2)},0)?2:-1;"
                )
            elif bs == b"\xac":
                code.append("if(!s->read(s,3,R(6),1,&tmp))return -1;")
                assign("al", "tmp", code)
                code.append("W(6,R(6)+(F(10)?-1:1));")
            elif bs == b"\xaa":
                code.append("if(!s->write(s,0,R(7),1,R(0)&255))return -1;")
                code.append("W(7,R(7)+(F(10)?-1:1));")
            elif op in ("rcr", "rcl") and bs[0] == 0xD1:
                reg, count = args.split(",")
                if reg not in regs or count != "1":
                    raise ValueError(args)
                code.append(f"x=R({regs.index(reg)});")
                if op == "rcl":
                    code.append("t=((x<<1)|F(0))&65535;y=x>>15;tmp=(t>>15)^y;")
                else:
                    code.append("t=(x>>1)|(F(0)<<15);y=x&1;tmp=((t^(t<<1))>>15)&1;")
                code.append("s->flags=(s->flags&~2049u)|y|(tmp<<11);")
                assign(reg, "t", code)
            elif 0xE0 <= bs[0] <= 0xE3:
                dst = num(args) & 65535
                if bs[0] != 0xE3:
                    code.append("W(1,R(1)-1);")
                test = ("R(1)&&!F(6)", "R(1)&&F(6)", "R(1)", "!R(1)")[bs[0] - 0xE0]
                code.append(f"s->ip={test}?{dst}:{end};return 1;")
            elif frame >= 3 and bs in (b"\xf3\xa6", b"\xf2\xae", b"\xae"):
                form = {b"\xae": 0, b"\xf3\xa6": 1, b"\xf2\xae": 2}[bs]
                code.append(f"s->ip={end};return s->transfer(s,10,{form},0)?2:-1;")
            elif frame >= 3 and op == "not" and args in regs:
                assign(args, f"~R({regs.index(args)})", code)
            elif frame >= 3 and op == "xchg" and bs[0] == 0x87 and "[" in args:
                reg, operand = args.split(",")
                if reg not in regs:
                    reg, operand = operand, reg
                if reg not in regs:
                    raise ValueError(args)
                seg, ea = addr(operand, 3)
                code.append(f"if(!s->read(s,{seg},{ea},258,&tmp))return -1;")
                code.append(
                    f"if(!s->write(s,{seg},{ea},258,R({regs.index(reg)})))return -1;"
                )
                assign(reg, "tmp", code)
            elif (
                frame >= 3
                and op == "jmp"
                and (bs[0] == 0xFF or bs[:2] == b"\x2e\xff")
                and args.startswith("word near [")
            ):
                seg, ea = addr(args.removeprefix("word near "), 3)
                code.append(
                    f"if(!s->read(s,{seg},{ea},2,&tmp))return -1;s->ip=tmp;return 1;"
                )
            elif op == "xchg":
                left, right = args.split(",")
                if not any(
                    left in group and right in group for group in (byte_regs, regs)
                ):
                    raise ValueError(args)
                code.append(f"x={source(left, code)};y={source(right, code)};")
                assign(left, "y", code)
                assign(right, "x", code)
            elif op == "lea":
                dest, arg = args.split(",")
                _, ea = addr(arg, 3)
                assign(dest, ea, code)
            elif op == "cbw":
                assign("ax", "(uint16_t)(int16_t)(int8_t)R(0)", code)
            elif op == "enter":
                allocation, level = args.split(",")
                code.append(
                    f"s->ip={end};return s->transfer(s,4,{num(allocation.removeprefix('word '))},{num(level.removeprefix('byte '))})?2:-1;"
                )
            elif op == "retf":
                code.append(
                    f"s->ip={end};return s->transfer(s,3,{num(args.removeprefix('word ')) if args else 0},0)?2:-1;"
                )
            elif op == "jmp" or (op.startswith("j") and 0x70 <= bs[0] <= 0x7F):
                dst = num(args)
                code.append(
                    f"s->ip={dst};return 1;"
                    if op == "jmp"
                    else f"s->ip={condition(bs[0])}?{dst}:{end};return 1;"
                )
            elif op == "call" and bs[0] == 0xE8:
                code.append(f"if(!push(s,{end}))return -1;s->ip={num(args)};return 1;")
            elif op == "call" and bs[0] == 0x9A:
                if not (all(ip + i in fix for i in range(1, 5)) or ip + 3 in words):
                    raise ValueError("unsupported far relocation")
                code.append(
                    f"s->ip={end};return s->transfer(s,1,p[1]|p[2]<<8,p[3]|p[4]<<8)?2:-1;"
                )
            elif op == "ret":
                code.append(
                    f"if(!pop(s,&tmp,{2 + (num(args.removeprefix('word ')) if args else 0)}))return -1;s->ip=tmp;return 1;"
                )
            elif op == "leave":
                code.append(
                    "if(!s->read(s,2,s->r[5]&s->stackmask,2,&tmp))return -1;s->r[4]=(s->r[4]&~s->stackmask)|((s->r[5]+2)&s->stackmask);W(5,tmp);"
                )
            elif op == "int":
                code.append(
                    f"s->ip={end};return s->transfer(s,2,{num(args.removeprefix('byte '))},0)?2:-1;"
                )
            elif op != "nop":
                raise ValueError(op)
        except (ValueError, KeyError):
            continue
        relocated = {i for i in range(len(bs)) if ip + i in fix}
        if relocated and op != "fpint":
            if bs[0] in (0x9A, 0xEA):
                if not relocated <= {1, 2, 3, 4}:
                    continue
            elif bs[0] == 0xC7 and ip + len(bs) - 2 in words:
                if relocated != {len(bs) - 2, len(bs) - 1}:
                    continue
            elif (
                (bs[0] != 0x68 and not 0xB8 <= bs[0] <= 0xBF)
                or ip + 1 not in words
                or relocated != {1, 2}
            ):
                continue
        guard = "||".join(
            [f"available<{len(bs)}"]
            + [
                f"p[{i}]!={v}"
                for i, v in enumerate(bs)
                if op == "fpint" or ip + i not in fix
            ]
        )
        prefix = bs[0] in (0x26, 0x2E, 0x36, 0x3E, 0x64, 0x65, 0x67)
        inner = bs[int(prefix)]
        ea = "[" in args and inner not in (0xA0, 0xA1, 0xA2, 0xA3)
        if prefix or ea:
            code.insert(0, f"s->transfer(s,6,{int(ea)},{inner if prefix else 0});")
        out.append(f"case {ip}:")
        if ip in loader_moves:
            out.append(
                f"if(available>=3&&p[0]==0xb8){{W(0,p[1]|p[2]<<8);s->ip={ip + 3};return 1;}}"
            )
        if ip in prologues:
            if bs == b"\x1e":
                out.append(
                    f"if(available>=2&&p[0]==0x8c&&p[1]==0xd8){{W(0,s->seg[3]);s->ip={ip + 2};return 1;}}"
                )
            out.append(f"if(available&&p[0]==0x90){{s->ip={ip + 1};return 1;}}")
        out.append(f"if({guard})return 0;")
        if frame == 4:
            out.append(f"s->ip={end};")
        out.extend(code)
        out.append("return 1;" if frame == 4 else f"s->ip={end};return 1;")
        accepted.append(ip)
    out += ["default:return 0;", "}}"]
    return "\n".join(out) + "\n", accepted


def roots(data, ordinal, segment=None):
    if segment is not None:
        offsets = discover(data).get(segment)
        if not offsets:
            float_sites = {}
            code_segment(data, segment, os_fixups=float_sites)
            if not float_sites:
                raise ValueError("no file-derived entry into that NE code segment")
            offsets = set(float_sites)
        return segment, offsets
    _, (cs, entry), exports = entry_table(data)
    if ordinal is not None:
        if ordinal not in exports:
            raise ValueError("unknown NE ordinal")
        seg, ip = exports[ordinal]
        return seg, {ip}
    if not cs:
        raise ValueError("module has no initial CS, select an export or segment")
    return cs, {entry} | {ip for seg, ip in exports.values() if seg == cs}


def float_interrupt(image, ip, kind, size):
    head = image[ip : ip + 3]
    if kind == 6 and head[:2] == b"\x90\x9b":
        return b"\xcd\x3d"
    if len(head) != 3 or head[0] != 0x9B or size < 3:
        return None
    if kind == 5 and 0xD8 <= head[1] <= 0xDF:
        patch = bytes((0xCD, 0x34 + head[1] - 0xD8))
    elif (
        kind in (2, 3, 4)
        and head[1] == (0x36, 0x2E, 0x26)[kind - 2]
        and 0xD8 <= head[2] <= 0xDF
    ):
        patch = bytes((0xCD, 0x3C, head[2] ^ ((4 - kind) * 0x40)))
    else:
        return None
    return patch + image[ip + len(patch) : ip + size]


def decode(image, fixups, entries, os_fixups=None, allocation=0):
    fetch = image.ljust(min(len(image) + 14, allocation), b"\0")
    rows = Disassembly(fetch)
    seen = {}
    pending = list(entries)
    while pending:
        ip = pending.pop()
        if ip in seen:
            continue
        if not 0 <= ip < len(image) and ip in entries:
            raise ValueError(f"NE entry outside segment at {ip:04x}")
        kind = os_fixups.get(ip) if os_fixups else None
        if not 0 <= ip < len(image) or (ip in fixups and not kind):
            continue
        bs, op, args = rows[ip]
        if kind:
            bs = float_interrupt(fetch, ip, kind, len(bs))
            if not bs:
                continue
            op, args = "fpint", str(bs[1])
        seen[ip] = bs, op, args
        pending.extend(near_successors(ip, bs, op, args, image, fixups))
    return seen


def hint(image, fixups, loader_moves=()):
    h = bytearray(128)
    struct.pack_into("<H", h, 4, 1)
    anchors = []

    def positions(start, stop):
        for window in (
            range((start + 15) & ~15, stop - 15, 16),
            range(start, stop - 15),
        ):
            for pos in window:
                if (
                    fixups.isdisjoint(range(pos, pos + 16))
                    and len(set(image[pos : pos + 16])) >= 11
                ):
                    yield pos

    for i in range(3):
        anchor = next(positions(i * len(image) // 3, (i + 1) * len(image) // 3), None)
        if anchor is None:
            windows = sorted({pos for pos in positions(0, len(image)) if pos % 16 == 0})
            if len(windows) < 3:
                if loader_moves and len(image) < 4 * 16:
                    anchors = witnesses(image, fixups)
                    break
                raise ValueError("insufficient immutable bytes for segment recognition")
            left, right = windows[0], windows[-1]
            middle = min(windows[1:-1], key=lambda pos: abs(2 * pos - left - right))
            anchors = [left, middle, right]
            break
        anchors.append(anchor)
    for i, anchor in enumerate(anchors):
        struct.pack_into("<H", h, 68 + 2 * i, anchor)
        h[74 + i * 16 : 90 + i * 16] = image[anchor : anchor + 16]
    struct.pack_into("<H", h, 122, len(image) - 1)
    struct.pack_into("<H", h, 126, 16)
    return h


def build(args):
    data = args.input.read_bytes()
    segment, entries = roots(data, args.ordinal, getattr(args, "segment", None))
    words = set()
    os_fixups = {}
    image, fix = code_segment(data, segment, word_operands=words, os_fixups=os_fixups)
    starts = entries if args.ordinal is not None else entries | os_fixups.keys()
    ne, _, exports = entry_table(data)
    table = ne + struct.unpack_from("<H", data, ne + 34)[0]
    allocation = (
        struct.unpack_from("<H", data, table + 8 * (segment - 1) + 6)[0] or 65536
    )
    seen = decode(image, fix, starts, os_fixups, allocation)
    prologues = {
        e + j for e in entries if image[e : e + 3] == b"\x1e\x58\x90" for j in (0, 1)
    }
    loader_moves = loader_mov_ax(
        image, (offset for owner, offset in exports.values() if owner == segment), fix
    )
    for offset in loader_moves.intersection(seen):
        prologues.update((offset, offset + 1))
        seen.setdefault(offset + 1, (b"\x90", "nop", ""))
    source, accepted = emit(
        seen,
        fix,
        words,
        frame=args.frame_version,
        prologues=prologues,
        loader_moves=loader_moves,
    )
    if not accepted:
        raise ValueError("no supported reachable sites")
    image = image.ljust(max(ip + len(seen[ip][0]) for ip in accepted), b"\0")
    mutable = set(fix)
    mutable.update(pos + i for pos in loader_moves for i in range(3))
    for match in re.finditer(rb"\x1e\x58\x90", image):
        mutable.update(range(match.start(), match.start() + 2))
    identity = hint(image, mutable, loader_moves)
    modules = Path(__file__).resolve().parents[1] / "modules"
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        c = work / "native.c"
        elf = work / "native.elf"
        binary = work / "native"
        c.write_text(source)
        cc = args.tool_prefix + "gcc"
        subprocess.run(
            [
                cc,
                "-march=rv32imafc_zicsr_zifencei_zaamo_zalrsc_xesploop_xespv2p1",
                "-mabi=ilp32f",
                "-Os",
                "-fno-builtin",
                "-nostdlib",
                "-Wl,-Ttext=0x4a000100,-e,ne_native,--no-relax",
                "-I" + str(modules),
                c,
                "-o",
                elf,
            ],
            check=True,
        )
        subprocess.run(
            [args.tool_prefix + "objcopy", "-O", "binary", elf, binary], check=True
        )
        symbols = subprocess.check_output(
            [args.tool_prefix + "nm", elf], text=True
        ).splitlines()
        pc = int(next(s.split()[0] for s in symbols if s.endswith(" T ne_native")), 16)
        payload = bytearray(256) + binary.read_bytes()
        end = len(payload)
        payload += image
        if not 0x4A000100 <= pc < 0x4A000000 + end or pc % 2 or len(payload) > 0x300000:
            raise ValueError("module exceeds slot or invalid entry")
        struct.pack_into(
            "<8I",
            payload,
            0,
            0x54524142,
            3,
            args.generation,
            0,
            len(image),
            args.frame_version,
            pc,
            {3: 1, 4: 2}.get(args.frame_version, 0),
        )
        struct.pack_into("<2I", payload, 56, 0x4A000000 + end, len(payload))
        payload[128:256] = identity
        header = struct.pack("<4sHHII", b"BART", 1, 3, len(payload), 0x4A000000)
        key = serialization.load_pem_private_key(args.key.read_bytes(), None)
        if not isinstance(key, ec.EllipticCurvePrivateKey) or not isinstance(
            key.curve, ec.SECP256R1
        ):
            raise TypeError("expected P-256 signing key")
        signature = key.sign(header + payload, ec.ECDSA(hashes.SHA256()))
        key.public_key().verify(signature, header + payload, ec.ECDSA(hashes.SHA256()))
        a, b = utils.decode_dss_signature(signature)
        file = header + a.to_bytes(32, "big") + b.to_bytes(32, "big") + payload
        if args.elf:
            args.elf.write_bytes(elf.read_bytes())
        if args.host_library:
            subprocess.run(
                [
                    "cc",
                    "-dynamiclib",
                    "-O2",
                    "-I" + str(modules),
                    c,
                    "-o",
                    args.host_library,
                ],
                check=True,
            )
        with tempfile.NamedTemporaryFile(dir=args.output.parent, delete=False) as f:
            try:
                f.write(file)
                f.close()
                os.replace(f.name, args.output)
            finally:
                Path(f.name).unlink(missing_ok=True)
    print(
        f"{args.output} segment {segment}, {len(accepted)}/{len(seen)} discovered sites, {len(file)} bytes"
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("input", type=Path)
    parser.add_argument("-o", "--output", required=True, type=Path)
    parser.add_argument("--generation", required=True, type=int)
    parser.add_argument("--key", required=True, type=Path)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--ordinal", type=int)
    group.add_argument("--segment", type=int)
    parser.add_argument("--frame-version", type=int, choices=(1, 2, 3, 4), default=1)
    parser.add_argument("--tool-prefix", default="riscv32-esp-elf-")
    parser.add_argument("--host-library", type=Path)
    parser.add_argument("--elf", type=Path)
    try:
        build(parser.parse_args())
    except (
        ValueError,
        TypeError,
        struct.error,
        OSError,
        subprocess.CalledProcessError,
    ) as e:
        parser.exit(1, f"{e}\n")
