import math, os, random, re, struct, sys
import numpy as np
from PIL import Image, ImageDraw

SVG = open('/Users/mark/git/me/esp386dx/docs/images/logo.svg').read()
PAL = np.array([(0,0,0),(128,0,0),(0,128,0),(128,128,0),(0,0,128),(128,0,128),(0,128,128),(128,128,128),
                (192,192,192),(255,0,0),(0,255,0),(255,255,0),(0,0,255),(255,0,255),(0,255,255),(255,255,255)], float)
B4 = np.array([[0,8,2,10],[12,4,14,6],[3,11,1,9],[15,7,13,5]])
B8 = np.block([[4*B4, 4*B4+2],[4*B4+3, 4*B4+1]]) / 64.0 - 0.5

def logo(text):
    a = np.zeros((32, 114, 4), np.uint8)
    for m in re.finditer(r'<path (fill="#([0-9a-f]{6})"|class="w") d="([^"]+)"', SVG):
        c = text if m.group(2) is None else tuple(int(m.group(2)[i:i+2], 16) for i in (0, 2, 4))
        for r in re.finditer(r'M(\d+) (\d+)h(\d+)', m.group(3)):
            x, y, w = map(int, r.groups())
            a[y, x:x+w] = (*c, 255)
    return a

GLYPHS = {'E': '0000fe6662687868606266fe00000000',
          'S': '00007cc6c660380c06c6c67c00000000',
          'P': '0000fc6666667c60606060f000000000',
          '3': '00007cc606063c060606c67c00000000',
          '8': '00007cc6c6c67cc6c6c6c67c00000000',
          '6': '00003860c0c0fcc6c6c6c67c00000000',
          'D': '0000f86c6666666666666cf800000000',
          'X': '0000c3c3663c18183c66c3c300000000'}

def word(text, color, adv=9):
    a = np.zeros((16, adv * len(text), 4), np.uint8)
    for i, ch in enumerate(text):
        for r, g in enumerate(bytes.fromhex(GLYPHS[ch])):
            for c in range(8):
                if g & (0x80 >> c):
                    a[r, i * adv + c] = (*color, 255)
    return a

def nearest(rgb):
    d = ((rgb[..., None, :] - PAL) ** 2).sum(-1)
    return PAL[d.argmin(-1)]

def quant(bg, mode):
    h, w, _ = bg.shape
    t = np.tile(B8, (h // 8 + 1, w // 8 + 1))[:h, :w, None]
    if mode == 16:
        return nearest(np.clip(bg + t * 96, 0, 255)).astype(np.uint8)
    return hi(np.clip(bg + t * np.array([8, 4, 8], float), 0, 255).astype(np.uint8))

def hi(a):
    a = a.copy()
    a[..., 0] = (a[..., 0] & 0xf8) | (a[..., 0] >> 5)
    a[..., 1] = (a[..., 1] & 0xfc) | (a[..., 1] >> 6)
    a[..., 2] = (a[..., 2] & 0xf8) | (a[..., 2] >> 5)
    return a

def paste(img, rgba, x, y, s, mode, shadow=0):
    a = np.kron(rgba, np.ones((s, s, 1), np.uint8))
    if mode == 16:
        a[..., :3] = nearest(a[..., :3].astype(float))
    im = Image.fromarray(a, 'RGBA')
    if shadow:
        sh = a.copy(); sh[..., :3] = 0
        img.paste(Image.fromarray(sh, 'RGBA'), (x + shadow, y + shadow), Image.fromarray(sh[..., 3]))
    img.paste(im, (x, y), im)

def col(c, mode):
    return tuple(int(v) for v in nearest(np.array(c, float))) if mode == 16 else c

def lerp(a, b, t):
    return np.array(a, float) + (np.array(b, float) - np.array(a, float)) * t

def dither(W, H, mode):
    k = H / 480
    y = np.linspace(0, 1, H)[:, None, None]
    bg = np.broadcast_to(lerp((0, 0, 96), (0, 136, 136), y ** 1.3), (H, W, 3)).copy()
    img = Image.fromarray(quant(bg, mode))
    L = logo((255, 255, 255)); T = word('ESP386DX', (255, 255, 255))
    s = max(1, round(6 * k)); ts = max(1, round(3 * k)); pad = round(24 * k)
    paste(img, L[:, :32], pad, pad, s, mode, shadow=s)
    paste(img, T, W - T.shape[1] * ts - pad, H - 16 * ts - pad, ts, mode, shadow=max(1, ts // 2))
    return img

def board(W, H, mode):
    k = H / 480
    rnd = random.Random(386)
    yy, xx = np.mgrid[0:H, 0:W]
    r = np.hypot((xx - W / 2) / W, (yy - H * .45) / H)
    bg = lerp((0, 70, 36), (0, 22, 14), np.clip(r * 1.6, 0, 1)[..., None])
    img = Image.fromarray(quant(bg, mode))
    d = ImageDraw.Draw(img)
    s = max(1, round(5 * k))
    cx, cy = W // 2, int(H * 0.45)
    x0, y0 = cx - 16 * s, cy - 16 * s
    tr = col((20, 160, 60), mode); via = col((192, 192, 192), mode); hole = col((0, 0, 0), mode)
    tw = max(2, round(2 * k)); g = 3 * s; sp = round(9 * k)
    def run(pts, end_via):
        d.line(pts, fill=tr, width=tw, joint='curve')
        if end_via:
            x, y = pts[-1]; q = round(4 * k)
            d.ellipse((x - q, y - q, x + q, y + q), fill=via)
            d.ellipse((x - q // 2, y - q // 2, x + q // 2, y + q // 2), fill=hole)
    for i in range(7):
        c = i - 3; a = (4 - abs(c)) * g; dd = abs(c) * sp; sg = (c > 0) - (c < 0)
        py = y0 + (7 + 3 * i) * s
        px = x0 + (7 + 3 * i) * s
        for side in (-1, 1):
            ex = x0 + (1 if side < 0 else 30) * s
            far = 0 if side < 0 else W
            v = rnd.random() < .35
            end = ex + side * (a + dd + rnd.randint(4, 14) * g) if v else far
            run([(ex, py), (ex + side * a, py), (ex + side * (a + dd), py + sg * dd), (end, py + sg * dd)], v)
            ey = y0 + (1 if side < 0 else 30) * s
            far = 0 if side < 0 else H
            v = rnd.random() < .35
            end = ey + side * (a + dd + rnd.randint(2, 6) * g) if v else far
            run([(px, ey), (px, ey + side * a), (px + sg * dd, ey + side * (a + dd)), (px + sg * dd, end)], v)
    for qx, qy in ((.14, .16), (.86, .84), (.84, .14), (.16, .86)):
        bx, by = int(W * qx), int(H * qy); n = 5; sx = 1 if qx < .5 else -1; sy = 1 if qy < .5 else -1
        for j in range(n):
            o = j * sp; l = round(40 * k)
            run([(bx - sx * l * 3, by + sy * o * 1.0 - sy * l), (bx - sx * (l - o * .4), by + sy * o - sy * l),
                 (bx + sx * o * .6, by + sy * o * .4 + sy * l * 0), (bx + sx * o * .6, by + sy * l * 1.5)][::1], True)
    L = logo((255, 255, 255))
    paste(img, L[:, :32], x0, y0, s, mode)
    ts = max(1, round(2 * k))
    T = word('ESP386DX', (255, 255, 255)); paste(img, T, W - T.shape[1] * ts - round(16 * k), H - 16 * ts - round(14 * k), ts, mode)
    return img

def trace(W, H, mode):
    k = H / 480
    yy, xx = np.mgrid[0:H, 0:W].astype(float)
    d = np.stack([(xx - W / 2) / H, -(yy - H * .42) / H, np.full_like(xx, 1.0)], -1)
    d /= np.linalg.norm(d, axis=-1, keepdims=True)
    o = np.broadcast_to(np.array([0, 1.3, -5.0]), d.shape)
    sph = [((1.5, 1.1, 2.2), 1.1, (210, 215, 220), .8), ((-1.6, .6, .6), .6, (200, 40, 40), .25),
           ((-.2, .4, -.8), .4, (240, 200, 40), .25), ((-3.6, 1.5, 5.5), 1.5, (40, 90, 200), .35)]
    lt = np.array([-.5, .9, -.6]); lt /= np.linalg.norm(lt)
    def hit(o, d):
        t = np.full(o.shape[:-1], np.inf); idx = np.full(o.shape[:-1], -1)
        for i, (c, r, _, _) in enumerate(sph):
            oc = o - np.array(c); b = (oc * d).sum(-1); q = b * b - (oc * oc).sum(-1) + r * r
            ti = np.where(q > 0, -b - np.sqrt(np.maximum(q, 0)), np.inf); ti = np.where(ti > 1e-3, ti, np.inf)
            m = ti < t; t = np.where(m, ti, t); idx = np.where(m, i, idx)
        tp = np.where(d[..., 1] < -1e-4, -o[..., 1] / np.minimum(d[..., 1], -1e-4), np.inf)
        tp = np.where(tp > 1e-3, tp, np.inf)
        m = tp < t; t = np.where(m, tp, t); idx = np.where(m, 9, idx)
        return t, idx
    def shade(o, d, depth):
        t, idx = hit(o, d)
        up = np.clip(d[..., 1], 0, 1)[..., None]
        c = lerp((200, 225, 240), (20, 60, 150), up ** .5)
        tt = np.where(np.isfinite(t), t, 0)[..., None]
        p = o + d * tt
        n = np.zeros_like(p); base = np.zeros_like(p); refl = np.zeros(t.shape)
        for i, (cc, r, colr, rf) in enumerate(sph):
            m = idx == i
            n[m] = (p[m] - np.array(cc)) / r; base[m] = colr; refl[m] = rf
        m = idx == 9
        n[m] = (0, 1, 0)
        chk = ((np.floor(p[..., 0]) + np.floor(p[..., 2])) % 2 == 0)
        base[m] = np.where(chk[..., None], (236, 230, 208), (0, 128, 128))[m]; refl[m] = .12
        st, si = hit(p + n * 1e-3, np.broadcast_to(lt, p.shape))
        lit = np.where(np.isfinite(st), .35, 1.0)[..., None]
        diff = np.clip((n * lt).sum(-1), 0, 1)[..., None]
        rd = d - 2 * (d * n).sum(-1, keepdims=True) * n
        spec = np.clip((rd * lt).sum(-1), 0, 1)[..., None] ** 40 * 255 * (lit == 1)
        surf = base * (.25 + .75 * diff * lit) + spec
        if depth:
            surf = surf * (1 - refl[..., None]) + shade(p + n * 1e-3, rd, depth - 1) * refl[..., None]
        fog = np.clip(tt / 60, 0, 1) ** .8
        surf = surf * (1 - fog) + np.array((200, 225, 240)) * fog
        return np.where((idx >= 0)[..., None], surf, c)
    img = Image.fromarray(quant(np.clip(shade(o, d, 2), 0, 255), mode))
    L = logo((255, 255, 255)); ts = max(1, round(2 * k))
    T = word('ESP386DX', (255, 255, 255)); sh = max(1, ts // 2)
    paste(img, L[:, :32], round(16 * k), round(14 * k), ts, mode, shadow=sh)
    paste(img, T, round(16 * k) + 40 * ts, round(14 * k) + 8 * ts, ts, mode, shadow=sh)
    return img

def moon(W, H, mode):
    k = H / 480
    rnd = random.Random(1993)
    yy, xx = np.mgrid[0:H, 0:W].astype(float)
    hz = int(H * .66); mx, my, mr = W * .72, H * .3, 50 * k
    t = np.clip(yy / hz, 0, 1)[..., None]
    bg = lerp((0, 0, 104), (0, 124, 124), t ** 1.6)
    glow = np.exp(-(((xx - mx) / (W * .34)) ** 2 + ((yy - my) / (H * .26)) ** 2))[..., None]
    bg = bg + glow * np.array((0, 44, 36))
    dm = np.hypot(xx - mx, yy - my)
    sh = np.clip(((xx - mx) + (yy - my)) / (2.2 * mr) + .5, 0, 1)[..., None]
    disc = lerp((250, 250, 250), (170, 170, 176), sh)
    for cx, cy, cr in ((-.45, -.25, .2), (.25, .1, .22), (-.1, .45, .16), (.4, -.45, .12), (-.5, .3, .1), (.05, -.6, .09)):
        c = np.hypot(xx - mx - cx * mr, yy - my - cy * mr) < cr * mr
        disc[c] -= 55
    bg = np.where((dm < mr)[..., None], disc, bg)
    x = np.arange(W) / W
    def ridge(base, amp, ph):
        return H * (base - amp * (.5 * np.sin(x * 5 + ph) + .3 * np.sin(x * 11 + ph * 2) + .2 * np.sin(x * 23 + ph * 3) + 1) / 2)
    for base, amp, ph, c in ((.63, .22, 1.0, (0, 56, 124)), (.655, .16, 4.2, (0, 0, 120))):
        m = (yy > ridge(base, amp, ph)[None, :]) & (yy < hz)
        bg[m] = c
    d = np.clip((yy - hz) / (H - hz), 0, 1)[..., None]
    bg = np.where((yy >= hz)[..., None], lerp((0, 0, 160), (0, 0, 116), d), bg)
    img = Image.fromarray(quant(np.clip(bg, 0, 255), mode))
    dr = ImageDraw.Draw(img)
    lw = max(1, round(k))
    for _ in range(int(110 * k * W / 640)):
        sx, sy = rnd.randrange(W), rnd.randrange(int(hz * .8))
        if math.hypot(sx - mx, sy - my) < mr * 1.3: continue
        q = lw if rnd.random() < .8 else lw * 2
        dr.rectangle((sx, sy, sx + q - 1, sy + q - 1), fill=col((255, 255, 255), mode) if rnd.random() < .6 else col((192, 192, 192), mode))
    dr.line((0, hz, W, hz), fill=col((0, 0, 0), mode), width=lw)
    step = max(2, round(3 * k))
    for y in range(hz + step, H, step):
        f = (y - hz) / (H - hz)
        for _ in range(int(6 + 10 * f)):
            l = rnd.randint(6, 40) * k * (.5 + f); sx = rnd.uniform(0, W)
            dr.line((sx, y, sx + l, y), fill=col(rnd.choice(((0, 0, 255), (0, 0, 128), (0, 0, 128))), mode), width=lw)
        hw = (10 + 46 * f) * k
        for _ in range(int(3 + 5 * f)):
            l = rnd.uniform(.3, 1) * hw; sx = mx + rnd.uniform(-hw, hw - l)
            c = rnd.choice(((0, 255, 255), (0, 255, 255), (0, 128, 128), (255, 255, 255)) if f < .7 else ((0, 255, 255), (0, 128, 128), (0, 128, 128)))
            dr.line((sx, y, sx + l, y), fill=col(c, mode), width=lw)
    blk = col((0, 0, 0), mode)
    def pine(bx, by, h):
        w = h * .2; tiers = 9
        dr.rectangle((bx - lw, by - h * .1, bx + lw, by), fill=blk)
        for y in range(int(h)):
            f = y / h; saw = (f * tiers) % 1
            hwid = w * f * (.45 + .75 * saw) + lw
            dr.line((bx - hwid, by - h + y, bx + hwid, by - h + y), fill=blk)
    dr.polygon([(0, H * .87), (W * .16, H * .9), (W * .44, H), (0, H)], fill=blk)
    dr.polygon([(W, H * .9), (W * .9, H * .95), (W * .8, H), (W, H)], fill=blk)
    for fx, fy, fh in ((.045, .9, .5), (.1, .91, .36), (.16, .92, .44), (.225, .94, .26), (.285, .96, .18), (.0, .9, .3),
                       (.985, .93, .44), (.955, .95, .3), (.905, .96, .2)):
        pine(W * fx, H * fy, H * fh)
    L = logo((255, 255, 255)); T = word('ESP386DX', (255, 255, 255))
    s = max(1, round(2 * k)); pad = round(16 * k)
    paste(img, L[:, :32], pad, pad, s, mode)
    paste(img, T, W - T.shape[1] * s - pad - round(70 * k), H - 16 * s - pad, s, mode, shadow=max(1, s // 2))
    return img

DESIGNS = {'grad': dither, 'chip': board, 'ball': trace, 'moon': moon}
SIZES = ((640, 480), (800, 600), (960, 600), (1024, 768), (1920, 1200))

def targets():
    for name in DESIGNS:
        for w, h in SIZES:
            for mode in (16, 65):
                if mode == 65 or w < 1920:
                    yield name, w, h, mode, f'{name}{w // 10}{"l" if mode == 16 else "h"}'

def save(path, img, mode):
    if mode == 16:
        pal = Image.new('P', (1, 1))
        pal.putpalette([int(v) for c in PAL for v in c])
        img.convert('RGB').quantize(palette=pal, dither=Image.Dither.NONE).save(path, optimize=True)
    else:
        Image.fromarray(hi(np.array(img.convert('RGB')))).save(path, optimize=True)

def header(w, h, bits, colors):
    row = (w * bits + 31) // 32 * 4
    off = 54 + 4 * colors
    return struct.pack('<2sIHHIIiiHHIIiiII', b'BM', off + row * h, 0, 0, off, 40, w, h, 1, bits, 0, row * h, 3780, 3780, colors, colors), row

def write(path, img, mode):
    a = np.array(img.convert('RGB'))
    h, w, _ = a.shape
    if mode == 16:
        idx = (a[..., None, :].astype(int) == PAL.astype(int)).all(-1)
        assert idx.any(-1).all()
        idx = idx.argmax(-1).astype(np.uint8)
        head, row = header(w, h, 4, 16)
        body = np.zeros((h, row), np.uint8)
        body[:, :w // 2] = (idx[:, 0::2] << 4) | idx[:, 1::2]
        pal = b''.join(bytes((int(b), int(g), int(r), 0)) for r, g, b in PAL)
    else:
        a = hi(a)
        head, row = header(w, h, 24, 0)
        body = np.zeros((h, row), np.uint8)
        body[:, :w * 3] = a[..., ::-1].reshape(h, w * 3)
        pal = b''
    open(path, 'wb').write(head + pal + body[::-1].tobytes())

def check(path, w, h, mode):
    d = open(path, 'rb').read()
    bits, colors = (4, 16) if mode == 16 else (24, 0)
    head, row = header(w, h, bits, colors)
    assert d[:54] == head and len(d) == 54 + 4 * colors + row * h, path
    if mode == 16:
        pal = np.frombuffer(d[54:118], np.uint8).reshape(16, 4)
        assert (pal[:, 2::-1] == PAL).all() and not pal[:, 3].any(), path
    else:
        a = np.frombuffer(d[54:], np.uint8).reshape(h, row)[:, :w * 3].reshape(h, w, 3)[..., ::-1]
        assert (hi(a) == a).all(), path
    assert len(np.unique(np.frombuffer(d[54 + 4 * colors:], np.uint8))) > 4, path

if __name__ == '__main__':
    here = os.path.dirname(os.path.abspath(__file__))
    for name, w, h, mode, stem in targets():
        png = os.path.join(here, stem + '.png')
        if sys.argv[1] == 'render':
            save(png, DESIGNS[name](w, h, mode), mode)
        else:
            img = Image.open(png)
            assert img.size == (w, h), png
            bmp = os.path.join(sys.argv[2], stem + '.bmp')
            write(bmp, img, mode)
            check(bmp, w, h, mode)
        print('pass', stem, f'{w}x{h}', '16 colors' if mode == 16 else '65k')
