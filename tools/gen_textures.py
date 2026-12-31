#!/usr/bin/env python3
"""Generates Saltgrave's textures, UI icons and bitmap fonts as PNG files.

Usage: gen_textures.py OUT_DIR

Everything is drawn procedurally (seeded, so output is reproducible) with the
standard library only. Textures are greyscale and tinted in-game by vertex
colour; icons and fonts are white-on-transparent and tinted by the UI.
"""
import math
import os
import random
import struct
import sys
import zlib


# ---- PNG writing ------------------------------------------------------------

def _chunk(tag, data):
    return (struct.pack('>I', len(data)) + tag + data +
            struct.pack('>I', zlib.crc32(tag + data) & 0xFFFFFFFF))


def write_png(path, width, height, pixels, channels):
    """pixels: flat list of ints, row-major; channels 1 (grey) or 4 (RGBA)."""
    ctype = {1: 0, 4: 6}[channels]
    raw = bytearray()
    stride = width * channels
    for y in range(height):
        raw.append(0)
        raw.extend(bytes(pixels[y * stride:(y + 1) * stride]))
    data = (b'\x89PNG\r\n\x1a\n' +
            _chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, ctype, 0, 0, 0)) +
            _chunk(b'IDAT', zlib.compress(bytes(raw), 9)) + _chunk(b'IEND', b''))
    with open(path, 'wb') as f:
        f.write(data)


def clamp8(v):
    return max(0, min(255, int(round(v))))


class Grey:
    def __init__(self, w, h, fill=128.0):
        self.w, self.h = w, h
        self.p = [float(fill)] * (w * h)

    def get(self, x, y):
        return self.p[(y % self.h) * self.w + (x % self.w)]

    def set(self, x, y, v):
        self.p[(y % self.h) * self.w + (x % self.w)] = v

    def add(self, x, y, v):
        self.p[(y % self.h) * self.w + (x % self.w)] += v

    def blur(self):
        out = Grey(self.w, self.h)
        for y in range(self.h):
            for x in range(self.w):
                s = 0.0
                for dy in (-1, 0, 1):
                    for dx in (-1, 0, 1):
                        s += self.get(x + dx, y + dy)
                out.set(x, y, s / 9.0)
        return out

    def save(self, path):
        write_png(path, self.w, self.h, [clamp8(v) for v in self.p], 1)


def value_noise(w, h, cell, rnd):
    """Tileable value noise in 0..1."""
    gw, gh = w // cell, h // cell
    grid = [[rnd.random() for _ in range(gw)] for _ in range(gh)]
    out = [0.0] * (w * h)
    for y in range(h):
        for x in range(w):
            fx, fy = x / cell, y / cell
            x0, y0 = int(fx) % gw, int(fy) % gh
            x1, y1 = (x0 + 1) % gw, (y0 + 1) % gh
            tx, ty = fx - int(fx), fy - int(fy)
            tx, ty = tx * tx * (3 - 2 * tx), ty * ty * (3 - 2 * ty)
            a = grid[y0][x0] * (1 - tx) + grid[y0][x1] * tx
            b = grid[y1][x0] * (1 - tx) + grid[y1][x1] * tx
            out[y * w + x] = a * (1 - ty) + b * ty
    return out


# ---- World textures -----------------------------------------------------------

def tex_floor(path):
    """Worn flagstones: irregular slabs, dark joints, chipped highlights."""
    rnd = random.Random(1107)
    S = 64
    g = Grey(S, S, 0)
    rows = [(0, 15, [0, 23, 41]), (15, 33, [9, 37]), (33, 47, [0, 19, 45]), (47, 64, [13, 30, 52])]
    n1, n2 = value_noise(S, S, 16, rnd), value_noise(S, S, 4, rnd)
    for y0, y1, cuts in rows:
        for i, x0 in enumerate(cuts):
            x1 = cuts[(i + 1) % len(cuts)]
            if x1 <= x0:
                x1 += S
            base = rnd.uniform(150, 205)
            for y in range(y0, y1):
                for x in range(x0, x1):
                    v = base + (n1[(y % S) * S + x % S] - 0.5) * 46 + (n2[(y % S) * S + x % S] - 0.5) * 26
                    edge = min(x - x0, x1 - 1 - x, y - y0, y1 - 1 - y)
                    if edge == 0:
                        v = 62 + rnd.uniform(-10, 10)          # joint
                    elif edge == 1:
                        v += 20 if (x - x0 == 1 or y - y0 == 1) else -24   # bevel
                    g.set(x, y, v)
    for _ in range(5):                                              # cracks
        x, y = rnd.randrange(S), rnd.randrange(S)
        dx, dy = rnd.choice([(1, 0), (0, 1), (1, 1), (1, -1)])
        for _ in range(rnd.randrange(6, 14)):
            g.add(x, y, -55)
            g.add(x + 1, y, 14)
            if rnd.random() < 0.4:
                x += rnd.choice([-1, 0, 1])
            x, y = x + dx, y + dy
    for _ in range(90):                                             # salt specks
        g.add(rnd.randrange(S), rnd.randrange(S), rnd.uniform(25, 60))
    g.save(path)


def tex_wall(path):
    """Large dressed blocks in staggered courses, with salt bleeding down."""
    rnd = random.Random(2203)
    S = 64
    g = Grey(S, S, 0)
    n1, n2 = value_noise(S, S, 16, rnd), value_noise(S, S, 4, rnd)
    for course in range(4):
        y0 = course * 16
        off = 0 if course % 2 == 0 else 16
        for bx in range(2):
            x0 = off + bx * 32
            base = rnd.uniform(140, 195)
            for y in range(y0, y0 + 16):
                for x in range(x0, x0 + 32):
                    v = base + (n1[(y % S) * S + x % S] - 0.5) * 50 + (n2[(y % S) * S + x % S] - 0.5) * 30
                    ex, ey = min(x - x0, x0 + 31 - x), min(y - y0, y0 + 15 - y)
                    if ex == 0 or ey == 0:
                        v = 48 + rnd.uniform(-8, 8)
                    elif y - y0 == 1:
                        v += 26
                    elif y0 + 15 - y == 1:
                        v -= 28
                    g.set(x, y, v)
    for _ in range(7):                                              # salt streaks
        x, y = rnd.randrange(S), rnd.randrange(S)
        for i in range(rnd.randrange(8, 22)):
            g.add(x, y + i, 42 * (1 - i / 22.0))
            if rnd.random() < 0.25:
                x += rnd.choice([-1, 1])
    g.save(path)


def tex_water(path):
    """Brine: soft tileable ripples with a few bright glints."""
    rnd = random.Random(3301)
    S = 32
    g = Grey(S, S, 0)
    n = value_noise(S, S, 8, rnd)
    for y in range(S):
        for x in range(S):
            u, v = 2 * math.pi * x / S, 2 * math.pi * y / S
            r = (math.sin(u * 2 + math.sin(v) * 1.3) + math.sin(v * 3 + math.cos(u * 2) * 1.1) +
                 math.sin((u + v) * 2))
            g.set(x, y, 150 + r * 22 + (n[y * S + x] - 0.5) * 40)
    for _ in range(14):
        x, y = rnd.randrange(S), rnd.randrange(S)
        for i in range(rnd.randrange(2, 5)):
            g.add(x + i, y, 70)
    g.blur().save(path)


# ---- Icons --------------------------------------------------------------------
# 16x16, drawn as ASCII: '#' bright, '+' mid, '.' dark outline, ' ' clear.

ICONS = {
    'icon_sweep': [
        "                ",
        "      ....      ",
        "    ..####..    ",
        "   .##++++##.   ",
        "  .#++....++#.  ",
        "  .#+.    .+#.  ",
        " .#+.  ..  .+#. ",
        " .#+. .##. .+#. ",
        " .#+. .##. .+#. ",
        " .#+.  ..  .+#. ",
        "  .#+.    .+#.  ",
        "  .#++....++#.  ",
        "   .##++++##.   ",
        "    ..####..    ",
        "      ....      ",
        "                ",
    ],
    'icon_lance': [
        "                ",
        "           .... ",
        "          .###. ",
        "         .####. ",
        "        .###+.  ",
        "       .##+..   ",
        "      .##+.     ",
        "     .#++.      ",
        "    .#+..       ",
        "   .#+.         ",
        "  .++.          ",
        " .++.           ",
        " ...            ",
        "                ",
        "                ",
        "                ",
    ],
    'icon_dodge': [
        "                ",
        "                ",
        "        ..      ",
        "        .#.     ",
        " ....   .##.    ",
        " .++.....###.   ",
        " .++.########.  ",
        " .++.#########. ",
        " .++.########.  ",
        " .++.....###.   ",
        " ....   .##.    ",
        "        .#.     ",
        "        ..      ",
        "                ",
        "                ",
        "                ",
    ],
    'icon_potion': [
        "                ",
        "      ....      ",
        "      .++.      ",
        "     ......     ",
        "      .##.      ",
        "      .##.      ",
        "     .####.     ",
        "    .######.    ",
        "   .###++###.   ",
        "   .##++++##.   ",
        "   .#++++++#.   ",
        "   .#++++++#.   ",
        "   .##++++##.   ",
        "    .######.    ",
        "     ......     ",
        "                ",
    ],
    'icon_weapon': [
        "                ",
        "            ... ",
        "           .##. ",
        "          .###. ",
        "         .###.  ",
        "        .###.   ",
        "       .###.    ",
        "  ..  .###.     ",
        "  .+..###.      ",
        "   .+###.       ",
        "    .++.        ",
        "   .+.++.       ",
        "  .+. .++.      ",
        " .+.   ...      ",
        " ..             ",
        "                ",
    ],
    'icon_armor': [
        "                ",
        "  ...      ...  ",
        " .###.    .###. ",
        " .####....####. ",
        " .############. ",
        "  .##########.  ",
        "  .###++++###.  ",
        "  .###++++###.  ",
        "  .###++++###.  ",
        "  .##########.  ",
        "  .##########.  ",
        "   .########.   ",
        "   .########.   ",
        "    ........    ",
        "                ",
        "                ",
    ],
    'icon_charm': [
        "                ",
        "     ......     ",
        "    .+....+.    ",
        "   .+.    .+.   ",
        "   .+.    .+.   ",
        "    .+.  .+.    ",
        "     .+..+.     ",
        "      .##.      ",
        "     .####.     ",
        "    .##++##.    ",
        "    .#++++#.    ",
        "    .##++##.    ",
        "     .####.     ",
        "      .##.      ",
        "       ..       ",
        "                ",
    ],
}


def write_icon(path, rows):
    px = []
    for row in rows:
        assert len(row) == 16, (path, row)
        for ch in row:
            px += {'#': [255, 255, 255, 255], '+': [150, 150, 150, 255],
                   '.': [16, 14, 18, 255], ' ': [0, 0, 0, 0]}[ch]
    write_png(path, 16, len(rows), px, 4)


# ---- Fonts --------------------------------------------------------------------
# Conventional 5x7 dot-matrix letterforms, stored as 5 column bytes per glyph
# (bit 0 = top row), for ASCII 32..126.

FONT_5X7 = [
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x5F, 0x00, 0x00, 0x00, 0x07, 0x00, 0x07, 0x00,
    0x14, 0x7F, 0x14, 0x7F, 0x14, 0x24, 0x2A, 0x7F, 0x2A, 0x12, 0x23, 0x13, 0x08, 0x64, 0x62,
    0x36, 0x49, 0x55, 0x22, 0x50, 0x00, 0x05, 0x03, 0x00, 0x00, 0x00, 0x1C, 0x22, 0x41, 0x00,
    0x00, 0x41, 0x22, 0x1C, 0x00, 0x14, 0x08, 0x3E, 0x08, 0x14, 0x08, 0x08, 0x3E, 0x08, 0x08,
    0x00, 0x50, 0x30, 0x00, 0x00, 0x08, 0x08, 0x08, 0x08, 0x08, 0x00, 0x60, 0x60, 0x00, 0x00,
    0x20, 0x10, 0x08, 0x04, 0x02, 0x3E, 0x51, 0x49, 0x45, 0x3E, 0x00, 0x42, 0x7F, 0x40, 0x00,
    0x42, 0x61, 0x51, 0x49, 0x46, 0x21, 0x41, 0x45, 0x4B, 0x31, 0x18, 0x14, 0x12, 0x7F, 0x10,
    0x27, 0x45, 0x45, 0x45, 0x39, 0x3C, 0x4A, 0x49, 0x49, 0x30, 0x01, 0x71, 0x09, 0x05, 0x03,
    0x36, 0x49, 0x49, 0x49, 0x36, 0x06, 0x49, 0x49, 0x29, 0x1E, 0x00, 0x36, 0x36, 0x00, 0x00,
    0x00, 0x56, 0x36, 0x00, 0x00, 0x08, 0x14, 0x22, 0x41, 0x00, 0x14, 0x14, 0x14, 0x14, 0x14,
    0x00, 0x41, 0x22, 0x14, 0x08, 0x02, 0x01, 0x51, 0x09, 0x06, 0x32, 0x49, 0x79, 0x41, 0x3E,
    0x7E, 0x11, 0x11, 0x11, 0x7E, 0x7F, 0x49, 0x49, 0x49, 0x36, 0x3E, 0x41, 0x41, 0x41, 0x22,
    0x7F, 0x41, 0x41, 0x22, 0x1C, 0x7F, 0x49, 0x49, 0x49, 0x41, 0x7F, 0x09, 0x09, 0x09, 0x01,
    0x3E, 0x41, 0x49, 0x49, 0x7A, 0x7F, 0x08, 0x08, 0x08, 0x7F, 0x00, 0x41, 0x7F, 0x41, 0x00,
    0x20, 0x40, 0x41, 0x3F, 0x01, 0x7F, 0x08, 0x14, 0x22, 0x41, 0x7F, 0x40, 0x40, 0x40, 0x40,
    0x7F, 0x02, 0x0C, 0x02, 0x7F, 0x7F, 0x04, 0x08, 0x10, 0x7F, 0x3E, 0x41, 0x41, 0x41, 0x3E,
    0x7F, 0x09, 0x09, 0x09, 0x06, 0x3E, 0x41, 0x51, 0x21, 0x5E, 0x7F, 0x09, 0x19, 0x29, 0x46,
    0x46, 0x49, 0x49, 0x49, 0x31, 0x01, 0x01, 0x7F, 0x01, 0x01, 0x3F, 0x40, 0x40, 0x40, 0x3F,
    0x1F, 0x20, 0x40, 0x20, 0x1F, 0x3F, 0x40, 0x38, 0x40, 0x3F, 0x63, 0x14, 0x08, 0x14, 0x63,
    0x07, 0x08, 0x70, 0x08, 0x07, 0x61, 0x51, 0x49, 0x45, 0x43, 0x00, 0x7F, 0x41, 0x41, 0x00,
    0x02, 0x04, 0x08, 0x10, 0x20, 0x00, 0x41, 0x41, 0x7F, 0x00, 0x04, 0x02, 0x01, 0x02, 0x04,
    0x40, 0x40, 0x40, 0x40, 0x40, 0x00, 0x01, 0x02, 0x04, 0x00, 0x20, 0x54, 0x54, 0x54, 0x78,
    0x7F, 0x48, 0x44, 0x44, 0x38, 0x38, 0x44, 0x44, 0x44, 0x20, 0x38, 0x44, 0x44, 0x48, 0x7F,
    0x38, 0x54, 0x54, 0x54, 0x18, 0x08, 0x7E, 0x09, 0x01, 0x02, 0x0C, 0x52, 0x52, 0x52, 0x3E,
    0x7F, 0x08, 0x04, 0x04, 0x78, 0x00, 0x44, 0x7D, 0x40, 0x00, 0x20, 0x40, 0x44, 0x3D, 0x00,
    0x7F, 0x10, 0x28, 0x44, 0x00, 0x00, 0x41, 0x7F, 0x40, 0x00, 0x7C, 0x04, 0x18, 0x04, 0x78,
    0x7C, 0x08, 0x04, 0x04, 0x78, 0x38, 0x44, 0x44, 0x44, 0x38, 0x7C, 0x14, 0x14, 0x14, 0x08,
    0x08, 0x14, 0x14, 0x18, 0x7C, 0x7C, 0x08, 0x04, 0x04, 0x08, 0x48, 0x54, 0x54, 0x54, 0x20,
    0x04, 0x3F, 0x44, 0x40, 0x20, 0x3C, 0x40, 0x40, 0x20, 0x7C, 0x1C, 0x20, 0x40, 0x20, 0x1C,
    0x3C, 0x40, 0x30, 0x40, 0x3C, 0x44, 0x28, 0x10, 0x28, 0x44, 0x0C, 0x50, 0x50, 0x50, 0x3C,
    0x44, 0x64, 0x54, 0x4C, 0x44, 0x00, 0x08, 0x36, 0x41, 0x00, 0x00, 0x00, 0x7F, 0x00, 0x00,
    0x00, 0x41, 0x36, 0x08, 0x00, 0x08, 0x04, 0x08, 0x10, 0x08,
]


def glyph_bitmap(code):
    """Return the glyph as rows of 0/1, trimmed to its inked columns."""
    cols = FONT_5X7[(code - 32) * 5:(code - 32) * 5 + 5]
    if chr(code).isdigit():
        used = list(range(5))            # digits stay fixed-width so numbers align
    else:
        used = [i for i in range(5) if cols[i]]
        used = list(range(used[0], used[-1] + 1)) if used else []
    return [[(cols[i] >> y) & 1 for i in used] for y in range(7)]


def scale2x(bm):
    """EPX/Scale2x: doubles a bitmap while keeping diagonals smooth."""
    h, w = len(bm), (len(bm[0]) if bm else 0)

    def px(x, y):
        return bm[y][x] if 0 <= x < w and 0 <= y < h else 0
    out = [[0] * (w * 2) for _ in range(h * 2)]
    for y in range(h):
        for x in range(w):
            p, a, b, c, d = px(x, y), px(x, y - 1), px(x + 1, y), px(x - 1, y), px(x, y + 1)
            e0 = a if (c == a and c != d and a != b) else p
            e1 = b if (a == b and a != c and b != d) else p
            e2 = c if (d == c and d != b and c != a) else p
            e3 = d if (b == d and b != a and d != c) else p
            out[y * 2][x * 2], out[y * 2][x * 2 + 1] = e0, e1
            out[y * 2 + 1][x * 2], out[y * 2 + 1][x * 2 + 1] = e2, e3
    return out


def write_font(out_dir, name, scale, codes, gradient=False):
    """Writes NAME.png + NAME.fnt (BMFont text format) for mkfont."""
    glyphs = {}
    for code in codes:
        bm = glyph_bitmap(code)
        for _ in range({1: 0, 2: 1, 4: 2}[scale]):
            bm = scale2x(bm)
        glyphs[code] = bm
    gh = 7 * scale
    cell_h = gh + 2
    atlas_w = 128 if scale == 1 else 256
    x, y, placed = 1, 1, {}
    for code in codes:
        gw = len(glyphs[code][0]) if glyphs[code] and glyphs[code][0] else 0
        cw = gw + 2
        if x + cw + 1 > atlas_w:
            x, y = 1, y + cell_h + 1
        placed[code] = (x, y, cw)
        x += cw + 1
    atlas_h = 1
    while atlas_h < y + cell_h + 1:
        atlas_h *= 2
    px = [0] * (atlas_w * atlas_h * 4)

    def put(xx, yy, r, g, b, a):
        i = (yy * atlas_w + xx) * 4
        px[i:i + 4] = [r, g, b, a]
    for code in codes:
        gx, gy, cw = placed[code]
        bm = glyphs[code]
        gw = cw - 2
        for yy in range(cell_h):
            for xx in range(cw):
                ix, iy = xx - 1, yy - 1
                ink = 0 <= ix < gw and 0 <= iy < gh and bm[iy][ix]
                if ink:
                    v = 255
                    if gradient:                 # lighter at the top, like chiselled metal
                        v = int(255 - 95 * (iy / (gh - 1)))
                    put(gx + xx, gy + yy, v, v, v, 255)
                    continue
                near = False
                for dy in (-1, 0, 1):
                    for dx in (-1, 0, 1):
                        jx, jy = ix + dx, iy + dy
                        if 0 <= jx < gw and 0 <= jy < gh and bm[jy][jx]:
                            near = True
                if near:
                    put(gx + xx, gy + yy, 10, 8, 12, 255)
    write_png(os.path.join(out_dir, name + '.png'), atlas_w, atlas_h, px, 4)
    gap = max(1, scale // 2 + (0 if scale == 1 else 0))
    lines = ['info face="%s" size=%d' % (name, gh),
             'common lineHeight=%d base=%d scaleW=%d scaleH=%d pages=1' % (cell_h + scale, gh + 1, atlas_w, atlas_h),
             'page id=0 file="%s.png"' % name,
             'chars count=%d' % len(codes)]
    for code in codes:
        gx, gy, cw = placed[code]
        if code == 32:
            lines.append('char id=32 x=0 y=0 width=%d height=1 xoffset=0 yoffset=0 xadvance=%d page=0 chnl=15'
                         % (3 * scale, 3 * scale))
            continue
        lines.append('char id=%d x=%d y=%d width=%d height=%d xoffset=-1 yoffset=0 xadvance=%d page=0 chnl=15'
                     % (code, gx, gy, cw, cell_h, cw - 2 + gap))
    with open(os.path.join(out_dir, name + '.fnt'), 'w') as f:
        f.write('\n'.join(lines) + '\n')


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else 'build/assets'
    os.makedirs(out, exist_ok=True)
    tex_floor(os.path.join(out, 'floor.png'))
    tex_wall(os.path.join(out, 'wall.png'))
    tex_water(os.path.join(out, 'water.png'))
    for name, rows in ICONS.items():
        write_icon(os.path.join(out, name + '.png'), rows)
    ascii_all = list(range(32, 127))
    write_font(out, 'font_small', 1, ascii_all)
    write_font(out, 'font_big', 2, ascii_all)
    write_font(out, 'font_title', 4, [32] + list(range(65, 91)), gradient=True)
    print('gen_textures: wrote 3 textures, %d icons, 3 fonts to %s' % (len(ICONS), out))


if __name__ == '__main__':
    main()
