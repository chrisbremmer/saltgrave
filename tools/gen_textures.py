#!/usr/bin/env python3
"""Generates Saltgrave's textures, UI icons and bitmap fonts as PNG files.

Usage: gen_textures.py OUT_DIR

Everything is drawn procedurally (seeded, so output is reproducible) with the
standard library only. World textures are 16-colour stone that the game
multiplies by baked torchlight; model grain is greyscale; icons and fonts are
white-on-transparent and tinted by the UI.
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

class Canvas:
    """A small tileable RGB image built from a tone map and colour ramps."""

    def __init__(self, size):
        self.s = size
        self.p = [[0.0, 0.0, 0.0] for _ in range(size * size)]

    def at(self, x, y):
        return self.p[(y % self.s) * self.s + (x % self.s)]

    def put(self, x, y, c):
        q = self.at(x, y)
        q[0], q[1], q[2] = c

    def blend(self, x, y, c, k):
        q = self.at(x, y)
        for i in range(3):
            q[i] += (c[i] - q[i]) * k

    def mul(self, x, y, k):
        q = self.at(x, y)
        for i in range(3):
            q[i] *= k

    def save(self, path):
        out = []
        for q in self.p:
            out.extend((clamp8(q[0]), clamp8(q[1]), clamp8(q[2]), 255))
        write_png(path, self.s, self.s, out, 4)


def ramp(stops, t):
    """Piecewise-linear colour ramp: stops = [(t, (r, g, b)), ...]."""
    t = max(stops[0][0], min(stops[-1][0], t))
    for (t0, c0), (t1, c1) in zip(stops, stops[1:]):
        if t <= t1:
            k = (t - t0) / max(1e-6, t1 - t0)
            return tuple(c0[i] + (c1[i] - c0[i]) * k for i in range(3))
    return stops[-1][1]


STONE = [(0.0, (22, 22, 28)), (0.35, (78, 76, 80)), (0.7, (142, 136, 128)), (1.0, (208, 200, 184))]
MOSS = (58, 84, 52)
SALT = (226, 226, 214)


def weather(c, rnd, n1, n2, moss=0.5, salt=70, cracks=5):
    """Shared ageing pass: moss in the dark joints, cracks, salt specks."""
    S = c.s
    for y in range(S):
        for x in range(S):
            q = c.at(x, y)
            lum = (q[0] + q[1] + q[2]) / 3.0
            if lum < 70 and n1[y * S + x] > 1.0 - moss:
                c.blend(x, y, MOSS, 0.55)
            elif n2[y * S + x] > 0.80 and n1[y * S + x] > 0.55:
                c.blend(x, y, MOSS, 0.22 * moss * 2)
    for _ in range(cracks):
        x, y = rnd.randrange(S), rnd.randrange(S)
        dx, dy = rnd.choice([(1, 0), (0, 1), (1, 1), (1, -1)])
        for _ in range(rnd.randrange(6, 15)):
            c.mul(x, y, 0.45)
            c.mul(x + 1, y + 1, 1.12)
            if rnd.random() < 0.45:
                x += rnd.choice([-1, 0, 1])
            x, y = x + dx, y + dy
    for _ in range(salt):
        c.blend(rnd.randrange(S), rnd.randrange(S), SALT, rnd.uniform(0.15, 0.5))


def tex_floor_a(path):
    """Worn flagstones: irregular slabs of slightly different stone, dark
    mossy joints, chipped edges."""
    rnd = random.Random(1107)
    S = 64
    c = Canvas(S)
    rows = [(0, 15, [0, 23, 41]), (15, 33, [9, 37]), (33, 47, [0, 19, 45]), (47, 64, [13, 30, 52])]
    n1, n2 = value_noise(S, S, 16, rnd), value_noise(S, S, 4, rnd)
    for y0, y1, cuts in rows:
        for i, x0 in enumerate(cuts):
            x1 = cuts[(i + 1) % len(cuts)]
            if x1 <= x0:
                x1 += S
            base = rnd.uniform(0.56, 0.80)
            hue = rnd.choice([(1.0, 1.0, 1.0), (1.06, 1.0, 0.92), (0.94, 1.0, 1.04), (1.0, 0.97, 0.90)])
            for y in range(y0, y1):
                for x in range(x0, x1):
                    k = n1[(y % S) * S + x % S]
                    v = base + (k - 0.5) * 0.20 + (n2[(y % S) * S + x % S] - 0.5) * 0.12
                    edge = min(x - x0, x1 - 1 - x, y - y0, y1 - 1 - y)
                    if edge == 0:
                        v = 0.39 + rnd.uniform(-0.03, 0.03)      # soft joints: the grid stays quiet
                    elif edge == 1:
                        v += 0.07 if (x - x0 == 1 or y - y0 == 1) else -0.07
                    col = ramp(STONE, v)
                    c.put(x, y, tuple(col[j] * hue[j] for j in range(3)))
    weather(c, rnd, n1, n2, cracks=3)
    c.save(path)


def tex_floor_b(path):
    """Chancel paving: dark slate squares set with a worn ochre inlay."""
    rnd = random.Random(1213)
    S = 64
    c = Canvas(S)
    n1, n2 = value_noise(S, S, 16, rnd), value_noise(S, S, 4, rnd)
    slate = [(0.0, (16, 18, 24)), (0.5, (82, 86, 100)), (1.0, (166, 170, 180))]
    ochre = [(0.0, (46, 34, 18)), (0.5, (104, 80, 42)), (1.0, (158, 132, 78))]
    for y in range(S):
        for x in range(S):
            lx, ly = x % 32, y % 32
            k = n1[y * S + x]
            v = 0.52 + (k - 0.5) * 0.22 + (n2[y * S + x] - 0.5) * 0.14
            edge = min(lx, 31 - lx, ly, 31 - ly)
            d = abs(lx - 15.5) + abs(ly - 15.5)                     # diamond distance
            if edge == 0:
                col = ramp(slate, 0.28)
            elif edge == 1:
                col = ramp(slate, v + (0.09 if (lx == 1 or ly == 1) else -0.09))
            elif 10.0 <= d < 12.5 or d < 2.5 or (edge in (4, 5) and d > 16):
                col = ramp(ochre, v + 0.12 - (0.25 if k > 0.66 else 0.0))    # worn inlay
            else:
                col = ramp(slate, v + (0.06 if ((x // 32 + y // 32) % 2) else -0.04))
            c.put(x, y, col)
    weather(c, rnd, n1, n2, moss=0.25, salt=40, cracks=4)
    c.save(path)


def tex_wall_a(path):
    """Large dressed blocks in staggered courses, water-stained, salt bleeding
    down from the joints."""
    rnd = random.Random(2203)
    S = 64
    c = Canvas(S)
    n1, n2 = value_noise(S, S, 16, rnd), value_noise(S, S, 4, rnd)
    for course in range(4):
        y0 = course * 16
        off = 0 if course % 2 == 0 else 16
        for bx in range(2):
            x0 = off + bx * 32
            base = rnd.uniform(0.50, 0.74)
            hue = rnd.choice([(1.0, 1.0, 1.0), (1.05, 1.0, 0.93), (0.93, 0.99, 1.05)])
            for y in range(y0, y0 + 16):
                for x in range(x0, x0 + 32):
                    v = base + (n1[(y % S) * S + x % S] - 0.5) * 0.24 + (n2[(y % S) * S + x % S] - 0.5) * 0.14
                    ex, ey = min(x - x0, x0 + 31 - x), min(y - y0, y0 + 15 - y)
                    if ex == 0 or ey == 0:
                        v = 0.12 + rnd.uniform(-0.03, 0.03)
                    elif y - y0 == 1 or x - x0 == 1:
                        v += 0.12
                    elif y0 + 15 - y == 1 or x0 + 31 - x == 1:
                        v -= 0.13
                    col = ramp(STONE, v)
                    c.put(x, y, tuple(col[j] * hue[j] for j in range(3)))
    for _ in range(9):                                              # stains and salt streaks
        x, y = rnd.randrange(S), rnd.randrange(S)
        salt = rnd.random() < 0.5
        for i in range(rnd.randrange(10, 26)):
            k = 1 - i / 26.0
            if salt:
                c.blend(x, y + i, SALT, 0.35 * k)
            else:
                c.mul(x, y + i, 1 - 0.35 * k)
                c.mul(x + 1, y + i, 1 - 0.2 * k)
            if rnd.random() < 0.25:
                x += rnd.choice([-1, 1])
    weather(c, rnd, n1, n2, moss=0.4, salt=30, cracks=3)
    c.save(path)


SKULL = ["....########....",
         "..############..",
         ".##############.",
         ".##############.",
         ".##############.",
         ".###..####..###.",
         ".##....##....##.",
         ".##....##....##.",
         ".###..####..###.",
         "..#####..#####..",
         "...####..####...",
         "...##########...",
         "...#.#.##.#.#...",
         "...#.#.##.#.#...",
         "....########....",
         "................"]


def tex_wall_b(path):
    """Ossuary wall: courses of skulls bedded in dark mortar between bands of
    stacked long bones."""
    rnd = random.Random(2311)
    S = 64
    c = Canvas(S)
    n1, n2 = value_noise(S, S, 16, rnd), value_noise(S, S, 4, rnd)
    bone = [(0.0, (30, 24, 20)), (0.4, (120, 104, 82)), (0.75, (196, 180, 148)), (1.0, (236, 226, 198))]
    for y in range(S):
        for x in range(S):
            c.put(x, y, ramp(STONE, 0.10 + (n2[y * S + x] - 0.5) * 0.08))
    for row in range(4):                                            # skull courses, 12 px tall bands
        y0 = row * 16 + 4
        if row % 2 == 1:                                            # alternate rows: bone ends
            for i in range(8):
                cx, cy = i * 8 + 4 + rnd.randrange(-1, 2), y0 + 5 + rnd.randrange(-1, 2)
                r = rnd.choice([2.6, 3.0, 3.3])
                tone = rnd.uniform(0.55, 0.85)
                for dy in range(-4, 5):
                    for dx in range(-4, 5):
                        d = math.sqrt(dx * dx + dy * dy)
                        if d <= r:
                            v = tone - d * 0.07 + (0.12 if dx + dy < -1 else 0) - (0.25 if d < 0.9 else 0)
                            c.put(cx + dx, cy + dy, ramp(bone, v))
            continue
        for i in range(4):
            x0 = i * 16 + (8 if row == 2 else 0)
            tone = rnd.uniform(0.62, 0.86)
            for sy, line in enumerate(SKULL):
                for sx, ch in enumerate(line):
                    if ch != '#':
                        continue
                    v = tone - sy * 0.022 + (0.10 if sx < 6 and sy < 5 else 0) + (n2[((y0 + sy) % S) * S + (x0 + sx) % S] - 0.5) * 0.12
                    if sy < 15 and sx < 15 and (SKULL[sy + 1][sx] != '#' or line[sx + 1] != '#'):
                        v -= 0.22
                    c.put(x0 + sx, y0 + sy - 2, ramp(bone, v))
    weather(c, rnd, n1, n2, moss=0.3, salt=20, cracks=0)
    c.save(path)


def tex_trim(path):
    """Smooth dressed stone with a chiselled margin: plinths, pilasters,
    column drums, thresholds."""
    rnd = random.Random(2417)
    S = 64
    c = Canvas(S)
    n1, n2 = value_noise(S, S, 16, rnd), value_noise(S, S, 4, rnd)
    for y in range(S):
        for x in range(S):
            lx, ly = x % 32, y % 32
            v = 0.62 + (n1[y * S + x] - 0.5) * 0.20 + (n2[y * S + x] - 0.5) * 0.10
            edge = min(lx, 31 - lx, ly, 31 - ly)
            if edge == 0:
                v = 0.14
            elif edge == 1:
                v += 0.13 if (lx == 1 or ly == 1) else -0.14
            elif edge == 4:
                v -= 0.16                                           # chiselled margin line
            elif edge == 5:
                v += 0.08
            elif (lx + ly) % 4 == 0:
                v -= 0.035                                          # tooling marks
            c.put(x, y, ramp(STONE, v))
    weather(c, rnd, n1, n2, moss=0.3, salt=45, cracks=3)
    c.save(path)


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
            g.set(x, y, 138 + r * 15 + (n[y * S + x] - 0.5) * 18)
    for _ in range(7):
        x, y = rnd.randrange(S), rnd.randrange(S)
        for i in range(rnd.randrange(2, 5)):
            g.add(x + i, y, 70)
    g.blur().save(path)


# ---- Material grain for models --------------------------------------------------

def tex_details(out_dir):
    """Small greyscale tiles multiplied over a model's vertex colours to give
    cloth, metal, hide and bone a little surface grain. Kept bright (the
    colour lives in the vertices) and seamless."""
    S = 32

    def save(name, fn, seed):
        rnd = random.Random(seed)
        n1, n2 = value_noise(S, S, 8, rnd), value_noise(S, S, 4, rnd)
        g = Grey(S, S, 0)
        for y in range(S):
            for x in range(S):
                g.set(x, y, fn(x, y, n1[y * S + x], n2[y * S + x], rnd))
        g.save(os.path.join(out_dir, 'tx_%s.png' % name))

    save('plain', lambda x, y, a, b, r: 255, 1)
    # Cloth: a coarse diagonal weave with soft folds.
    save('cloth', lambda x, y, a, b, r:
         222 + (18 if (x + y) % 4 < 2 else -14) + (10 if (x - y) % 8 == 0 else 0) + (a - 0.5) * 44, 2)
    # Metal: brushed streaks, a hammered sheen and the odd pit.
    save('metal', lambda x, y, a, b, r:
         214 + math.sin(y * 1.9 + a * 5) * 14 + (b - 0.5) * 40 + (-70 if r.random() < 0.02 else 0), 3)
    # Leather: pebbled grain with creases.
    save('leather', lambda x, y, a, b, r:
         210 + (b - 0.5) * 60 + (-26 if (x * 3 + y * 5) % 11 == 0 else 0) + r.uniform(-8, 8), 4)
    # Drowned flesh: blotchy, veined.
    save('flesh', lambda x, y, a, b, r:
         218 + (a - 0.5) * 70 + (-34 if abs(math.sin(x * 0.4 + b * 6) + math.cos(y * 0.4 + a * 5)) < 0.12 else 0), 5)
    # Scales / shell plates: overlapping rows of rounded plates.
    def scale(x, y, a, b, r):
        row = y // 8
        cx = (x + (4 if row % 2 else 0)) % 8 - 3.5
        cy = y % 8 - 2.0
        d = math.sqrt(cx * cx + cy * cy)
        return 232 - d * 13 + (20 if cy < 0 and abs(cx) < 2 else 0) + (a - 0.5) * 24
    save('scale', scale, 6)
    # Bone: pale, porous, hairline cracks.
    save('bone', lambda x, y, a, b, r:
         228 + (b - 0.5) * 30 + (-60 if r.random() < 0.035 else 0) + (-22 if (x + int(a * 9)) % 13 == 0 else 0), 7)
    # Wood: long grain with knots.
    save('wood', lambda x, y, a, b, r:
         212 + math.sin(x * 1.4 + math.sin(y * 0.2 + a * 4) * 2.5) * 26 + (b - 0.5) * 20, 8)
    # Stone for props: speckled and chipped.
    save('stone', lambda x, y, a, b, r:
         208 + (a - 0.5) * 60 + (b - 0.5) * 34 + (-48 if r.random() < 0.04 else 0), 9)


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


def epx_rows(rows):
    """Double an icon, rounding its diagonals (the EPX pixel-art scaler)."""
    h, w = len(rows), len(rows[0])

    def px(x, y):
        return rows[min(max(y, 0), h - 1)][min(max(x, 0), w - 1)]
    out = []
    for y in range(h):
        top, bottom = '', ''
        for x in range(w):
            p, a, b, c, d = px(x, y), px(x, y - 1), px(x + 1, y), px(x - 1, y), px(x, y + 1)
            top += a if c == a and c != d and a != b else p
            top += b if a == b and a != c and b != d else p
            bottom += c if d == c and d != b and c != a else p
            bottom += d if b == d and b != a and d != c else p
        out += [top, bottom]
    return out


def write_icon(path, rows):
    px = []
    for row in rows:
        assert len(row) in (16, 32), (path, row)
        for ch in row:
            px += {'#': [255, 255, 255, 255], '+': [150, 150, 150, 255],
                   '.': [16, 14, 18, 255], ' ': [0, 0, 0, 0]}[ch]
    write_png(path, len(rows[0]), len(rows), px, 4)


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
    if chr(code) in DESCENDERS:
        art = DESCENDERS[chr(code)]
        used = [i for i in range(5) if any(r[i] == '#' for r in art)]
        used = list(range(used[0], used[-1] + 1))
        return [[1 if r[i] == '#' else 0 for i in used] for r in art]
    cols = FONT_5X7[(code - 32) * 5:(code - 32) * 5 + 5]
    if chr(code).isdigit():
        used = list(range(5))            # digits stay fixed-width so numbers align
    else:
        used = [i for i in range(5) if cols[i]]
        used = list(range(used[0], used[-1] + 1)) if used else []
    rows = [[(cols[i] >> y) & 1 for i in used] for y in range(7)]
    rows += [[0] * len(used) for _ in range(DESCENT)]
    return rows


# Letters that hang below the line. Without these a "g" reads as a "9".
DESCENT = 2
DESCENDERS = {
    'g': [".....", ".....", ".####", "#...#", "#...#", "#...#", ".####", "....#", ".###."],
    'j': ["...#.", ".....", "..##.", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."],
    'p': [".....", ".....", "####.", "#...#", "#...#", "#...#", "####.", "#....", "#...."],
    'q': [".....", ".....", ".####", "#...#", "#...#", "#...#", ".####", "....#", "....#"],
    'y': [".....", ".....", "#...#", "#...#", "#...#", "#...#", ".####", "....#", ".###."],
}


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
    cap_h = 7 * scale                    # baseline stays where it was
    gh = (7 + DESCENT) * scale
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
                        v = int(255 - 95 * min(1.0, iy / (cap_h - 1)))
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
    lines = ['info face="%s" size=%d' % (name, cap_h),
             'common lineHeight=%d base=%d scaleW=%d scaleH=%d pages=1' % (cap_h + 2 + scale, cap_h + 1, atlas_w, atlas_h),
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
    tex_floor_a(os.path.join(out, 'floor_a.png'))
    tex_floor_b(os.path.join(out, 'floor_b.png'))
    tex_wall_a(os.path.join(out, 'wall_a.png'))
    tex_wall_b(os.path.join(out, 'wall_b.png'))
    tex_trim(os.path.join(out, 'trim.png'))
    tex_water(os.path.join(out, 'water.png'))
    tex_details(out)
    for name, rows in ICONS.items():
        write_icon(os.path.join(out, name + '.png'), rows)
    for name in ('icon_weapon', 'icon_armor', 'icon_charm'):     # inventory detail panel
        write_icon(os.path.join(out, name + '_big.png'), epx_rows(ICONS[name]))
    ascii_all = list(range(32, 127))
    write_font(out, 'font_small', 1, ascii_all)
    write_font(out, 'font_big', 2, ascii_all)
    write_font(out, 'font_title', 4, [32] + list(range(65, 91)), gradient=True)
    print('gen_textures: wrote 15 textures, %d icons, 3 fonts to %s' % (len(ICONS) + 3, out))


if __name__ == '__main__':
    main()
