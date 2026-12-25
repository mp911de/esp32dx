import argparse
import struct
import subprocess
import tempfile
from pathlib import Path

import le
import sys
from le_module import PAGE, SLOT, witnesses

ABI = 0x20004
PREFIXES = {0x26: 0, 0x2E: 1, 0x36: 2, 0x3E: 3, 0x64: 4, 0x65: 5}


class Unsupported(ValueError):
    pass


class Insn:
    def __init__(self, data, at, holes):
        self.data, self.at, self.pos, self.holes = data, at, 0, holes
        self.seg, self.wide, self.a16, self.rep = None, 4, False, 0
        self.mod = self.reg = self.rm = None
        self.next, self.operands = [], []
        self.stop = False

    def byte(self):
        if self.at + self.pos >= len(self.data) or self.pos >= 15:
            raise Unsupported("truncated")
        if self.at + self.pos in self.holes:
            raise Unsupported("relocated opcode")
        v = self.data[self.at + self.pos]
        self.pos += 1
        return v

    def imm(self, n, signed=False):
        k = self.pos
        raw = self.data[self.at + k : self.at + k + n]
        if len(raw) != n or k + n > 15:
            raise Unsupported("truncated")
        self.pos += n
        if n == 4:
            self.operands.append(k)
            return f"L32({k})"
        if any(self.at + k + i in self.holes for i in range(n)):
            raise Unsupported("narrow relocation")
        return f"{int.from_bytes(raw, 'little', signed=signed) & 0xFFFFFFFF}u"

    def rel(self, n):
        k = self.pos
        text = self.imm(n, signed=True)
        if any(self.at + k + i in self.holes for i in range(n)):
            self.live = k
        else:
            move = int.from_bytes(self.data[self.at + k : self.at + k + n], "little", signed=True)
            self.next.append((self.at + self.pos + move) & 0xFFFFFFFF)
        return text

    def modrm(self):
        v = self.byte()
        self.mod, self.reg, self.rm = v >> 6, (v >> 3) & 7, v & 7
        if self.mod == 3:
            return
        seg = 3
        if self.a16:
            terms = [["R16(3)", "R16(6)"], ["R16(3)", "R16(7)"], ["R16(5)", "R16(6)"], ["R16(5)", "R16(7)"],
                     ["R16(6)"], ["R16(7)"], ["R16(5)"], ["R16(3)"]][self.rm]
            if self.rm in (2, 3, 6):
                seg = 2
            if self.mod == 0 and self.rm == 6:
                terms, seg = [self.imm(2)], 3
            elif self.mod:
                terms = [*terms, self.imm(self.mod, signed=True)]
            self.ea = "((" + "+".join(terms) + ")&65535u)"
        else:
            terms = []
            base = self.rm
            if self.rm == 4:
                sib = self.byte()
                scale, index, base = sib >> 6, (sib >> 3) & 7, sib & 7
                if index != 4:
                    terms.append(f"(R32({index})<<{scale})")
            if base == 5 and self.mod == 0:
                terms.append(self.imm(4))
            else:
                terms.append(f"R32({base})")
                if base in (4, 5):
                    seg = 2
            if self.mod:
                terms.append(self.imm(1 if self.mod == 1 else 4, signed=True))
            self.ea = "(" + "+".join(terms) + ")"
        self.default = seg

    @property
    def ds(self):
        return 3 if self.seg is None else self.seg

    @property
    def es(self):
        return self.default if self.seg is None else self.seg

    @property
    def mem(self):
        return self.mod != 3

    def load(self, n, out="x", hold=False):
        if self.mem:
            return f"RD({self.es},{self.ea},{n}{'|LE_HOLD' if hold else ''},{out});"
        return f"{out}={reg(self.rm, n)};"

    def store(self, n, v, hold=False):
        if self.mem:
            return f"WR({self.es},{self.ea},{n}{'|LE_HOLD' if hold else ''},{v});"
        return put(self.rm, n, v)


def reg(i, n):
    return f"R{8 * n}({i})"


def put(i, n, v):
    return f"s->r[{i}]={v};" if n == 4 else f"w{8 * n}(s,{i},{v});"


def decode(data, at, holes):
    i = Insn(data, at, holes)
    b = i.byte()
    while b in PREFIXES or b in (0x66, 0x67, 0xF2, 0xF3):
        if b in PREFIXES:
            i.seg = PREFIXES[b]
        elif b == 0x66:
            i.wide = 2
        elif b == 0x67:
            i.a16 = True
        else:
            i.rep = 1 if b == 0xF3 else 2
        b = i.byte()
    w = i.wide
    i.code = emit(i, b, w)
    return i


def jump(i, cond, n):
    d = i.rel(n)
    return f"if({cond})s->ip+={d};" if cond else f"s->ip+={d};"


def emit(i, b, w):
    n = w if b & 1 else 1
    if i.rep and not (0xA4 <= b <= 0xA7 or 0xAA <= b <= 0xAF):
        raise Unsupported("repeat prefix")
    if b == 0x0F:
        return emit0f(i, i.byte(), w)
    if b < 0x40 and b & 7 < 6:
        op, form = b >> 3, b & 7
        if form < 4:
            i.modrm()
            if form < 2:
                out = i.load(n, "x", hold=op != 7) + f"t=alu(s,{op},{n},x,{reg(i.reg, n)});"
                return out + (i.store(n, "t", hold=True) if op != 7 else "")
            out = i.load(n, "y") + f"t=alu(s,{op},{n},{reg(i.reg, n)},y);"
            return out + (put(i.reg, n, "t") if op != 7 else "")
        return f"t=alu(s,{op},{n},{reg(0, n)},{i.imm(n)});" + (put(0, n, "t") if op != 7 else "")
    if b in (0x06, 0x0E, 0x16, 0x1E):
        return push_seg(b >> 3, w)
    if b in (0x07, 0x1F):
        return pop_seg(b >> 3, w)
    if b < 0x40:
        raise Unsupported("decimal")
    if b < 0x50:
        r = b & 7
        return f"t=step1(s,{int(b >= 0x48)},{w},{reg(r, w)});" + put(r, w, "t")
    if b < 0x58:
        return f"if(!push(s,{reg(b & 7, w)},{w}))return 0;"
    if b < 0x60:
        return f"if(!pop(s,&t,{w},{w}))return 0;" + put(b & 7, w, "t")
    if b in (0x60, 0x61) and w == 4:
        return f"if(!{'pushall' if b == 0x60 else 'popall'}(s))return 0;"
    if b == 0x63:
        i.modrm()
        return i.load(2, "x", hold=i.mem) + (
            f"y=R16({i.reg});if((x&3)<(y&3)){{s->flags|=64;t=(x&~3u)|(y&3);{i.store(2, 't', hold=True)}}}else s->flags&=~64u;"
        ) if not i.mem else unsupported("arpl memory")
    if b in (0x68, 0x6A):
        return f"if(!push(s,{i.imm(w if b == 0x68 else 1, signed=True)},{w}))return 0;"
    if b in (0x69, 0x6B):
        i.modrm()
        return i.load(w, "x") + f"t=imul2(s,{w},x,{i.imm(w if b == 0x69 else 1, signed=True)});" + put(i.reg, w, "t")
    if 0x6C <= b <= 0x6F:
        raise Unsupported("string port")
    if 0x70 <= b < 0x80:
        return jump(i, f"cond(s,{b & 15})", 1)
    if 0x80 <= b < 0x84:
        i.modrm()
        op = i.reg
        head = i.load(n, "x", hold=op != 7)
        return head + f"t=alu(s,{op},{n},x,{i.imm(n if b == 0x81 else 1, signed=True)});" + (
            i.store(n, "t", hold=True) if op != 7 else "")
    if b in (0x84, 0x85):
        i.modrm()
        return i.load(n, "x") + f"alu(s,4,{n},x,{reg(i.reg, n)});"
    if b in (0x86, 0x87):
        i.modrm()
        return i.load(n, "x", hold=True) + f"t={reg(i.reg, n)};" + i.store(n, "t", hold=True) + put(i.reg, n, "x")
    if b in (0x88, 0x89):
        i.modrm()
        return i.store(n, reg(i.reg, n))
    if b in (0x8A, 0x8B):
        i.modrm()
        return i.load(n, "x") + put(i.reg, n, "x")
    if b == 0x8C:
        i.modrm()
        if i.reg > 5:
            raise Unsupported("segment")
        return i.store(2, f"s->seg[{i.reg}]") if i.mem else put(i.rm, w, f"s->seg[{i.reg}]")
    if b == 0x8D:
        i.modrm()
        if not i.mem:
            raise Unsupported("lea register")
        return put(i.reg, w, i.ea)
    if b == 0x8E:
        i.modrm()
        if i.reg in (1, 2) or i.reg > 5:
            raise Unsupported("segment")
        return i.load(2, "x") + load_seg(i.reg, "x")
    if b == 0x8F:
        i.modrm()
        if i.reg:
            raise Unsupported("pop form")
        if not i.mem:
            return f"if(!pop(s,&t,{w},{w}))return 0;" + put(i.rm, w, "t")
        return f"if(!pop(s,&t,{w},{w}))return 0;" + i.store(w, "t")
    if b == 0x90:
        return ";"
    if b < 0x98:
        r = b & 7
        return f"x={reg(0, w)};t={reg(r, w)};" + put(0, w, "t") + put(r, w, "x")
    if b == 0x98:
        return "s->r[0]=sx(s->r[0],2);" if w == 4 else "w16(s,0,sx(s->r[0],1));"
    if b == 0x99:
        return "s->r[2]=(N32)((int32_t)s->r[0]>>31);" if w == 4 else "w16(s,2,(R16(0)>>15)?65535:0);"
    if b in (0x9A, 0xEA):
        off, sel = i.imm(w), i.imm(2)
        i.stop = b == 0xEA
        return f"s->a={off};s->b={sel};s->c={int(w == 2)};return {'LE_CALLF' if b == 0x9A else 'LE_JMPF'};"
    if b == 0x9C:
        return f"if(!push(s,s->flags&~0x30000u,{w}))return 0;"
    if b == 0x9D:
        keep = "0x20000u" if w == 4 else "0xffff0000u"
        return (f"if(!pop(s,&t,{w},{w}))return 0;s->flags=(((s->flags&{keep})|(t&~{keep}))&s->flagmask)|2;return LE_POPF;")
    if b == 0x9E:
        return "s->flags=(((s->flags&~255u)|R8(4))&s->flagmask)|2;"
    if b == 0x9F:
        return "w8(s,4,s->flags);"
    if 0xA0 <= b < 0xA4:
        off = i.imm(2 if i.a16 else 4)
        return f"RD({i.ds},{off},{n},x);" + put(0, n, "x") if b < 0xA2 else f"WR({i.ds},{off},{n},{reg(0, n)});"
    if b in (0xA8, 0xA9):
        return f"alu(s,4,{n},{reg(0, n)},{i.imm(n)});"
    if 0xA4 <= b < 0xB0:
        return string(i, b, n)
    if 0xB0 <= b < 0xB8:
        return f"w8(s,{b & 7},{i.imm(1)});"
    if 0xB8 <= b < 0xC0:
        return put(b & 7, w, i.imm(w))
    if b in (0xC0, 0xC1, 0xD0, 0xD1, 0xD2, 0xD3):
        i.modrm()
        head = i.load(n, "x", hold=True)
        count = i.imm(1) if b < 0xD0 else "1u" if b < 0xD2 else "R8(1)"
        op = 4 if i.reg == 6 else i.reg
        return head + f"if(shift(s,{op},{n},x,{count},&t)){{{i.store(n, 't', hold=True)}}}"
    if b in (0xC2, 0xC3):
        i.stop = True
        extra = i.imm(2) if b == 0xC2 else "0u"
        return f"if(!pop(s,&t,{w},{w}+{extra}))return 0;s->ip=t;"
    if b in (0xC4, 0xC5):
        i.modrm()
        if not i.mem:
            raise Unsupported("far pointer register")
        return far_load(i, 0 if b == 0xC4 else 3, w)
    if b in (0xC6, 0xC7):
        i.modrm()
        if i.reg:
            raise Unsupported("mov form")
        return i.store(n, i.imm(n))
    if b == 0xC8:
        size, level = i.imm(2), i.byte()
        if level & 31 or w != 4:
            raise Unsupported("enter level")
        return (f"x=s->r[4];RD(2,(x-4-{size})&s->stackmask,1|LE_HOLD,y);WR(2,(x-4)&s->stackmask,4,s->r[5]);"
                f"spadd(s,-4u-{size});s->r[5]=(x-4)&s->stackmask;")
    if b == 0xC9:
        return (f"RD(2,s->r[5]&s->stackmask,{w},t);s->r[4]=(s->r[4]&~s->stackmask)|((s->r[5]+{w})&s->stackmask);"
                + put(5, w, "t"))
    if b in (0xCA, 0xCB):
        i.stop = True
        extra = i.imm(2) if b == 0xCA else "0u"
        return f"s->a={extra};s->c={int(w == 2)};return LE_RETF;"
    if b == 0xCD:
        number = i.byte()
        if number == 0x20:
            i.service = True
            i.next.append(i.at + 6)
        return f"s->a={number};return LE_INT;"
    if b == 0xCF:
        i.stop = True
        return f"s->c={int(w == 2)};return LE_IRET;"
    if b == 0xD7:
        ea = "((R16(3)+R8(0))&65535u)" if i.a16 else "(R32(3)+R8(0))"
        return f"RD({i.ds},{ea},1,x);w8(s,0,x);"
    if 0xE0 <= b < 0xE4:
        count = "R16(1)" if i.a16 else "R32(1)"
        if b == 0xE3:
            return jump(i, f"!{count}", 1)
        dec = put(1, 2 if i.a16 else 4, count + "-1")
        return dec + jump(i, count + {0xE0: "&&!F(6)", 0xE1: "&&F(6)", 0xE2: ""}[b], 1)
    if b in (0xE4, 0xE5, 0xEC, 0xED):
        return f"s->a={i.imm(1) if b < 0xE8 else 'R16(2)'};s->b={n};return LE_IN;"
    if b in (0xE6, 0xE7, 0xEE, 0xEF):
        return f"s->a={i.imm(1) if b < 0xE8 else 'R16(2)'};s->b={n};return LE_OUT;"
    if b == 0xE8:
        return f"if(!push(s,s->ip,{w}))return 0;" + jump(i, "", w) if w == 4 else unsupported("call16")
    if b in (0xE9, 0xEB):
        if w != 4:
            raise Unsupported("jmp16")
        i.stop = True
        return jump(i, "", 4 if b == 0xE9 else 1)
    if b == 0xF5:
        return "s->flags^=1u;"
    if b in (0xF6, 0xF7):
        i.modrm()
        op = i.reg
        if op < 2:
            return i.load(n, "x") + f"alu(s,4,{n},x,{i.imm(n)});"
        head = i.load(n, "x", hold=op < 4)
        if op == 2:
            return head + "t=~x;" + i.store(n, "t", hold=True)
        if op == 3:
            return head + f"t=neg(s,{n},x);" + i.store(n, "t", hold=True)
        if op < 6:
            return head + f"mul1(s,{op & 1},{n},x);"
        return head + f"if(!div1(s,{op & 1},{n},x))return 0;"
    if b in (0xF8, 0xF9):
        return "s->flags&=~1u;" if b == 0xF8 else "s->flags|=1u;"
    if b == 0xFA:
        return "s->flags&=~512u;"
    if b == 0xFB:
        return "s->flags|=512u;return LE_STI;"
    if b in (0xFC, 0xFD):
        return "s->flags&=~1024u;" if b == 0xFC else "s->flags|=1024u;"
    if b in (0xFE, 0xFF):
        i.modrm()
        op = i.reg
        if op < 2:
            return i.load(n, "x", hold=True) + f"t=step1(s,{op},{n},x);" + i.store(n, "t", hold=True)
        if b == 0xFE or op == 7 or (op in (3, 5) and not i.mem):
            raise Unsupported("group 5")
        i.stop = op in (4, 5)
        if op in (3, 5):
            return (f"RD({i.es},{i.ea},{w + 2},t);RD({i.es},{i.ea},{w},s->a);RD({i.es},{i.ea}+{w},2,s->b);"
                    f"s->c={int(w == 2)};return {'LE_CALLF' if op == 3 else 'LE_JMPF'};")
        if op == 6:
            return i.load(w, "x") + f"if(!push(s,x,{w}))return 0;"
        if w != 4:
            raise Unsupported("near transfer 16")
        return i.load(4, "x") + ("if(!push(s,s->ip,4))return 0;" if op == 2 else "") + "s->ip=x;"
    raise Unsupported(f"opcode {b:02x}")


def unsupported(why):
    raise Unsupported(why)


def push_seg(sg, w):
    return (f"x=(s->r[4]-{w})&s->stackmask;WR(2,x,2,s->seg[{sg}]);spadd(s,-{w}u);")


def load_seg(sg, v):
    return f"s->a={sg};s->b={v};return LE_LOADSEG;"


def pop_seg(sg, w):
    return f"RD(2,s->r[4]&s->stackmask,2,x);spadd(s,{w});" + load_seg(sg, "x")


def far_load(i, sg, w):
    return (f"RD({i.es},{i.ea},{w + 2},t);RD({i.es},{i.ea},{w},x);RD({i.es},{i.ea}+{w},2,y);"
            + put(i.reg, w, "x") + load_seg(sg, "y"))


def string(i, b, n):
    if i.rep or b in (0xA4, 0xA5):
        kind = {0xA4: 0, 0xA6: 1, 0xAA: 2, 0xAC: 3, 0xAE: 4}[b & ~1]
        if kind == 3:
            raise Unsupported("rep lods")
        return f"s->a={kind}|{n}<<4|{int(i.a16)}<<8;s->b={i.ds};s->c={i.rep};return LE_STRING;"
    si = "R16(6)" if i.a16 else "R32(6)"
    di = "R16(7)" if i.a16 else "R32(7)"
    a16 = int(i.a16)
    move_si, move_di = f"advance(s,6,{n},{a16});", f"advance(s,7,{n},{a16});"
    if b < 0xA8:
        return f"RD({i.ds},{si},{n},x);RD(0,{di},{n},y);alu(s,7,{n},x,y);" + move_si + move_di
    if b < 0xAC:
        return f"WR(0,{di},{n},{reg(0, n)});" + move_di
    if b < 0xAE:
        return f"RD({i.ds},{si},{n},x);" + put(0, n, "x") + move_si
    return f"RD(0,{di},{n},y);alu(s,7,{n},{reg(0, n)},y);" + move_di


def emit0f(i, b, w):
    if 0x80 <= b < 0x90:
        if w != 4:
            raise Unsupported("jcc16")
        return jump(i, f"cond(s,{b & 15})", 4)
    if 0x90 <= b < 0xA0:
        i.modrm()
        return i.store(1, f"cond(s,{b & 15})")
    if b in (0xA0, 0xA8):
        return push_seg(4 + (b == 0xA8), w)
    if b in (0xA1, 0xA9):
        return pop_seg(4 + (b == 0xA9), w)
    if b in (0xA3, 0xAB, 0xB3, 0xBB):
        i.modrm()
        op = (b >> 3) & 3
        if i.mem:
            if w != 4 or i.a16:
                raise Unsupported("bit string")
            i.ea = f"({i.ea}+(((N32)((int32_t)R32({i.reg})>>5))<<2))"
        return i.load(w, "x", hold=op > 0) + f"if(bits(s,{op},x,{reg(i.reg, w)},{w},&t)){{{i.store(w, 't', hold=True)}}}"
    if b == 0xBA:
        i.modrm()
        if i.reg < 4:
            raise Unsupported("bit form")
        op = i.reg - 4
        head = i.load(w, "x", hold=op > 0)
        return head + f"if(bits(s,{op},x,{i.imm(1)},{w},&t)){{{i.store(w, 't', hold=True)}}}"
    if b in (0xA4, 0xA5, 0xAC, 0xAD):
        i.modrm()
        if w != 4:
            raise Unsupported("shld16")
        head = i.load(4, "x", hold=True)
        count = "R8(1)" if b & 1 else i.imm(1)
        return head + f"if(shd(s,{int(b >= 0xAC)},x,R32({i.reg}),{count},&t)){{{i.store(4, 't', hold=True)}}}"
    if b == 0xAF:
        i.modrm()
        return i.load(w, "x") + f"t=imul2(s,{w},{reg(i.reg, w)},x);" + put(i.reg, w, "t")
    if b in (0xB4, 0xB5):
        i.modrm()
        if not i.mem:
            raise Unsupported("far pointer register")
        return far_load(i, b - 0xB0, w)
    if b in (0xB6, 0xB7, 0xBE, 0xBF):
        i.modrm()
        n = 2 if b & 1 else 1
        return i.load(n, "x") + put(i.reg, w, f"sx(x,{n})" if b >= 0xBE else "x")
    if b in (0xBC, 0xBD):
        i.modrm()
        if w != 4:
            raise Unsupported("scan16")
        return i.load(4, "x") + f"if(scan(s,{int(b == 0xBC)},x,&t))s->r[{i.reg}]=t;"
    raise Unsupported(f"opcode 0f{b:02x}")


def short_witnesses(obj):
    data = obj.data[:PAGE]
    holes = {f.offset + k for f in obj.fixups for k in range(4)}
    at = data.find(b"\xcd\x20")
    while at >= 0:
        holes.update(range(at, at + 6))
        at = data.find(b"\xcd\x20", at + 2)
    runs, start = [], None
    for k in range(len(data) + 1):
        if k < len(data) and k not in holes and (start is None or k - start < 16):
            start = k if start is None else start
            continue
        if start is not None:
            runs.append((start, k - start))
        start = k if k < len(data) and k not in holes else None
    runs = sorted(sorted(runs, key=lambda r: (-len(set(data[r[0] : r[0] + r[1]])), r[0]))[:3])
    if sum(n for _, n in runs) < 4:
        raise ValueError("no fixed bytes to identify")
    return (runs * 3)[:3] if len(runs) < 3 else runs


def entries(image, ordinal, data, header):
    obj = image.objects[ordinal - 1]
    roots = {f.addend for o in image.objects for f in o.fixups if f.target == ordinal and 0 <= f.addend < len(obj.data)}
    return roots


def discover(obj, roots):
    holes = {f.offset + k for f in obj.fixups for k in range(4)}
    relative = {f.offset: f for f in obj.fixups if f.relative}
    seen, failed = {}, {}

    def walk(starts):
        work = list(starts)
        while work:
            at = work.pop()
            if at in seen or at in failed or not 0 <= at < len(obj.data):
                continue
            try:
                i = decode(obj.data, at, holes)
            except Unsupported as e:
                failed[at] = str(e)
                continue
            seen[at] = i
            live = getattr(i, "live", None)
            if live is not None and at + live in relative:
                f = relative[at + live]
                work.append(f.addend if f.target == discover.ordinal else -1)
            work.extend(i.next)
            if not i.stop and not getattr(i, "service", False):
                work.append(at + i.pos)

    walk(roots)
    reached = len(seen)
    at = 0
    while at < len(obj.data):
        if at in seen:
            at += 6 if getattr(seen[at], "service", False) else seen[at].pos
            continue
        walk([at])
        at += seen[at].pos if at in seen else 1
    return seen, failed, reached


def source(obj, seen):
    size = len(obj.data)
    lines = ['#include "le-ops.h"', f"static const uint8_t length[{size}]={{"]
    lines.append(",".join(str(seen[k].pos) if k in seen else "0" for k in range(size)) + "};")
    def spans(i):
        return sum(k << 4 * n for n, k in enumerate(i.operands))

    lines.append(f"static const uint8_t live[{size}]={{{','.join(str(spans(seen[k])) if k in seen else '0' for k in range(size))}}};")
    lines.append(f"#ifdef LE_HOST\nstatic const uint8_t image[{size}]={{{','.join(map(str, obj.data))}}};")
    lines.append("#else\nextern const uint8_t image[];\n#endif")
    for page in range(0, size, PAGE):
        sites = [k for k in range(page, min(page + PAGE, size)) if k in seen]
        lines.append(f"NI int part{page // PAGE}(LeFrame*s,const uint8_t*p,N32 at){{N32 x=0,y=0,t=0;(void)x;(void)y;(void)t;(void)p;switch(at){{")
        same = {}
        for k in sites:
            same.setdefault(seen[k].code, []).append(k)
        for code, where in same.items():
            lines.append("".join(f"case {k}:" for k in where) + "{" + code + "return 1;}")
        lines.append("default:return 0;}}")
    lines.append("int le_native(LeFrame*s,const uint8_t*p,N32 at){")
    lines.append(f"if(at>={size}u)return 0;")
    lines.append("if(p[0]==255&&(p[1]==21||p[1]==37)&&image[at]==205&&at+1<sizeof length&&image[at+1]==32){N32 x;RD(3,L32(2),4,x);s->ip+=6;"
                 "if(p[1]==21&&!push(s,s->ip,4))return 0;s->ip=x;return 1;}")
    lines.append("N32 n=length[at];if(!n)return 0;")
    lines.append("N32 u=live[at]&15,v=live[at]>>4;for(N32 i=0;i<n;i++){if(u&&i-u<4)continue;if(v&&i-v<4)continue;if(p[i]!=image[at+i])return 0;}")
    lines.append("s->ip+=n;switch(at>>12){")
    lines.extend(f"case {k}:return part{k}(s,p,at);" for k in range((size + PAGE - 1) // PAGE))
    lines.append("}return 0;}")
    return "\n".join(lines) + "\n"


def host_code(library):
    commands, at, text, entry = struct.unpack_from("<I", library, 16)[0], 32, None, None
    for _ in range(commands):
        command, size = struct.unpack_from("<II", library, at)
        if command == 0x19:
            segment = library[at + 8 : at + 24].rstrip(b"\0")
            if segment == b"__TEXT":
                text = struct.unpack_from("<QQQQ", library, at + 24)
            elif segment != b"__LINKEDIT":
                raise RuntimeError(f"host code has a {segment.decode()} segment")
        if command == 2:
            symbols, count, strings, _ = struct.unpack_from("<IIII", library, at + 8)
            for i in range(count):
                name, _, _, _, value = struct.unpack_from("<IBBHQ", library, symbols + 16 * i)
                if library[strings + name :].split(b"\0", 1)[0] == b"_le_native":
                    entry = value
        at += size
    address, _, offset, size = text
    return struct.pack("<I", entry - address) + library[offset : offset + size]


def produce(data, member, ordinal, generation, prefix, host=None, native=True):
    image = le.modules(data)[member]
    if not 1 <= ordinal <= len(image.objects):
        raise ValueError("invalid LE object ordinal")
    obj = image.objects[ordinal - 1]
    if not obj.code32:
        raise ValueError("expected executable 32-bit object")
    try:
        anchors, pages = witnesses(obj)
        runs = [(pos, 16) for pos in anchors]
    except ValueError:
        pages = [0xFFFF] * ((len(obj.data) + PAGE - 1) // PAGE)
        runs = short_witnesses(obj)
    discover.ordinal = ordinal
    seen, failed, reached = discover(obj, entries(image, ordinal, data, None))
    if not seen:
        raise ValueError("no supported instruction sites")
    modules = Path(__file__).resolve().parents[1] / "modules"
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        (work / "le.c").write_text(source(obj, seen))
        if host:
            library = work / "le.dylib"
            subprocess.run(["cc", "-dynamiclib", "-O1", "-w", "-DLE_HOST", f"-I{modules}", work / "le.c", "-o", library], check=True)
            host.write_bytes(host_code(library.read_bytes()))
        if not native:
            return None, seen, failed, reached
        (work / "slot.ld").write_text(
            "ENTRY(le_native) SECTIONS { . = 0x4a000100; .text : { *(.text*) } .rodata : { *(.rodata*) *(.srodata*) } "
            ".state : { *(.sbss*) *(.bss*) *(.sdata*) *(.data*) } image = ALIGN(., 4) + " + str(2 * len(pages) + (-2 * len(pages) % 4)) + "; "
            'ASSERT(SIZEOF(.state) == 0, "module has mutable state") }\n')
        subprocess.run([prefix + "gcc", "-march=rv32imafc_zicsr_zifencei", "-mabi=ilp32f", "-Os", "-ffreestanding", "-w",
                        "-nostdlib", "-mno-relax", "-msmall-data-limit=0", f"-I{modules}", "-Wl,--build-id=none,--no-relax,-T," + str(work / "slot.ld"),
                        work / "le.c", "-lgcc", "-o", work / "le.elf"], check=True)
        subprocess.run([prefix + "objcopy", "-O", "binary", work / "le.elf", work / "le.bin"], check=True)
        symbols = {p[2]: int(p[0], 16) for p in (x.split() for x in subprocess.check_output([prefix + "nm", work / "le.elf"], text=True).splitlines()) if len(p) == 3}
        code = (work / "le.bin").read_bytes()
    table = 256 + len(code) + (-len(code) % 4)
    guest = symbols["image"] - SLOT
    if guest != table + 2 * len(pages) + (-2 * len(pages) % 4):
        raise ValueError("embedded image moved")
    length = guest + len(obj.data)
    if length > 3 << 20:
        raise ValueError(f"payload exceeds executable slot: {length}")
    result = bytearray(length)
    struct.pack_into("<16I", result, 0, 0x54524142, ABI, generation, 0, len(obj.data), 1, symbols["le_native"],
                     len(pages), SLOT + table, 0, 0, 0, 0, 0, SLOT + guest, length)
    struct.pack_into("<H", result, 132, 1)
    for i, (pos, n) in enumerate(runs):
        struct.pack_into("<H16s", result, 152 + 18 * i, pos, obj.data[pos : pos + n])
        result[206 + i] = n
    struct.pack_into("<H", result, 254, 8)
    result[256 : 256 + len(code)] = code
    struct.pack_into(f"<{len(pages)}H", result, table, *pages)
    result[guest:] = obj.data
    return result, seen, failed, reached


if __name__ == "__main__":
    try:
        cli = argparse.ArgumentParser()
        cli.add_argument("input", type=Path)
        cli.add_argument("output", type=Path)
        cli.add_argument("--member", default="")
        cli.add_argument("--object", type=int, required=True)
        cli.add_argument("--generation", type=int, default=1)
        cli.add_argument("--prefix", default="riscv32-esp-elf-")
        cli.add_argument("--host-code", type=Path)
        args = cli.parse_args()
        payload, seen, failed, reached = produce(args.input.read_bytes(), args.member, args.object, args.generation, args.prefix, args.host_code)
        args.output.write_bytes(payload)
        print(args.output, "sites", len(seen), "reached", reached, "refused", len(failed), "bytes", len(payload))
    except ValueError as refusal:
        print(refusal, file=sys.stderr)
        sys.exit(3)
