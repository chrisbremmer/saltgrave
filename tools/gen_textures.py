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

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))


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


def weather(c, rnd, n1, n2, moss=0.5, salt=70, cracks=5, crack=0.45):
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
            c.mul(x, y, crack)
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
            base = rnd.uniform(0.62, 0.74)
            hue = rnd.choice([(1.0, 1.0, 1.0), (1.03, 1.0, 0.96), (0.97, 1.0, 1.02), (1.0, 0.985, 0.95)])
            for y in range(y0, y1):
                for x in range(x0, x1):
                    k = n1[(y % S) * S + x % S]
                    v = base + (k - 0.5) * 0.11 + (n2[(y % S) * S + x % S] - 0.5) * 0.07
                    edge = min(x - x0, x1 - 1 - x, y - y0, y1 - 1 - y)
                    if edge == 0:
                        v = 0.52 + rnd.uniform(-0.02, 0.02)      # joints three quarters of the stone
                    elif edge == 1:
                        v += 0.04 if (x - x0 == 1 or y - y0 == 1) else -0.04
                    col = ramp(STONE, v)
                    c.put(x, y, tuple(col[j] * hue[j] for j in range(3)))
    weather(c, rnd, n1, n2, cracks=2, crack=0.72, salt=40)
    c.save(path)


def tex_floor_b(path):
    """Reliquary and chancel paving, four 32-texel tiles of dark slate: the
    first is set with a worn ochre diamond, the other three are plain flags
    (whole, halved, and halved then split)."""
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
            v = 0.53 + (k - 0.5) * 0.11 + (n2[y * S + x] - 0.5) * 0.08
            edge = min(lx, 31 - lx, ly, 31 - ly)
            d = abs(lx - 15.5) + abs(ly - 15.5)                     # diamond distance
            quarter = x // 32 + y // 32 * 2
            if quarter:
                # Plain flags: each slab has its own edges and a slightly different tone.
                x0, x1, y0, y1 = 0, 31, 0, 31
                if quarter == 2:
                    y0, y1 = (0, 14) if ly < 15 else (15, 31)
                    v += 0.02 if ly < 15 else -0.02
                elif quarter == 3:
                    x0, x1 = (0, 18) if lx < 19 else (19, 31)
                    v += -0.015 if lx < 19 else 0.025
                    if lx >= 19:
                        y0, y1 = (0, 20) if ly < 21 else (21, 31)
                edge = min(lx - x0, x1 - lx, ly - y0, y1 - ly)
                if edge == 0:
                    col = ramp(slate, 0.40)
                elif edge == 1:
                    col = ramp(slate, v + (0.04 if (lx - x0 == 1 or ly - y0 == 1) else -0.04))
                else:
                    col = ramp(slate, v)
                c.put(x, y, col)
                continue
            if edge == 0:
                col = ramp(slate, 0.40)
            elif edge == 1:
                col = ramp(slate, v + (0.045 if (lx == 1 or ly == 1) else -0.045))
            elif 10.0 <= d < 12.5 or d < 2.5 or (edge in (4, 5) and d > 16):
                col = ramp(ochre, v + 0.12 - (0.25 if k > 0.66 else 0.0))    # worn inlay
                col = tuple(a * 0.68 + b * 0.32 for a, b in zip(col, ramp(slate, v - 0.04)))   # sunk into the stone
            else:
                col = ramp(slate, v - 0.04)
            c.put(x, y, col)
    weather(c, rnd, n1, n2, moss=0.25, salt=25, cracks=2, crack=0.72)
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
    bone = [(0.0, (30, 24, 20)), (0.4, (106, 94, 76)), (0.75, (164, 152, 128)), (1.0, (196, 188, 166))]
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


def tex_wall_c(path):
    """The ossuary's plain panel: dressed ashlar round an arched niche that
    holds one skull. Drawn with texels 8 to 56 across a 2 m bay."""
    rnd = random.Random(2357)
    S = 64
    c = Canvas(S)
    n1, n2 = value_noise(S, S, 16, rnd), value_noise(S, S, 4, rnd)
    for y in range(S):
        for x in range(S):
            course = y // 16
            lx, ly = (x + (16 if course % 2 else 0)) % 32, y % 16
            v = 0.46 + (n1[y * S + x] - 0.5) * 0.20 + (n2[y * S + x] - 0.5) * 0.12
            if lx == 0 or ly == 0:
                v = 0.14
            elif lx == 1 or ly == 1:
                v += 0.09
            elif lx == 31 or ly == 15:
                v -= 0.11
            # The niche: straight sides under a round head, in a dressed surround.
            dx = abs(x - 31.5)
            d = dx - 11.0 if y >= 32 else math.hypot(dx, y - 32) - 11.0
            d = max(d, y - 52.0)
            if d < 0:
                v = 0.06 + max(0, y - 40) * 0.008
            elif d < 3:
                v = 0.68 - d * 0.06 if y < 52 else 0.80
            c.put(x, y, ramp(STONE, v))
    bone = [(0.0, (30, 24, 20)), (0.4, (96, 84, 68)), (0.75, (150, 138, 116)), (1.0, (182, 174, 152))]
    for sy, line in enumerate(SKULL[:15]):
        for sx, ch in enumerate(line):
            if ch == '#':
                c.put(24 + sx, 37 + sy, ramp(bone, 0.72 - sy * 0.025))
    weather(c, rnd, n1, n2, moss=0.3, salt=20, cracks=2)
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
    """Brine: a quiet swell crossed by a few long, sharp, tapered highlights."""
    rnd = random.Random(3301)
    S = 32
    g = Grey(S, S, 0)
    n = value_noise(S, S, 8, rnd)
    for y in range(S):
        for x in range(S):
            u, v = 2 * math.pi * x / S, 2 * math.pi * y / S
            r = (math.sin(u + math.sin(v) * 1.3) + math.sin(v * 3 + math.cos(u * 2) * 1.1) +
                 math.sin((u + v * 2)))
            g.set(x, y, 122 + r * 13 + (n[y * S + x] - 0.5) * 14)
    g = g.blur()
    # Thin wavering streaks. The texture is stretched twice as far along its
    # height, so they run down it: narrow on screen and long.
    # Unevenly placed, and no two alike in length or brightness: a long bright one,
    # a few middling, and short faint flecks between them.
    for x, y, length, lift in ((2, 3, 15, 96), (7, 21, 5, 44), (11, 12, 9, 70), (13, 29, 3, 56),
                               (19, 1, 6, 34), (22, 17, 12, 62), (27, 8, 4, 80), (29, 25, 8, 40)):
        lean = rnd.choice((-1, 1))
        for j in range(length):
            k = math.sin(math.pi * (j + 0.5) / length)          # tapered to both ends
            bend = lean if length // 4 <= j < length - length // 3 else 0
            g.add(x + bend, y + j, lift * k)
            g.add(x + bend + 1, y + j, -0.26 * lift * k)         # the trough beside the crest
    # A second, fainter set crossing at about 60 degrees on the water (the texels
    # are twice as long as wide there, so the slope here is shallow).
    for x, y, length, lift in ((4, 26, 11, 52), (17, 9, 8, 40), (24, 14, 13, 46), (9, 3, 5, 34)):
        for j in range(length):
            k = math.sin(math.pi * (j + 0.5) / length)
            yy = y + int(round(j * 0.3))
            g.add(x + j, yy, lift * k)
            g.add(x + j, yy + 1, -0.26 * lift * k)
    g.save(path)


def tex_seal(path):
    """The chancel's seal: a sun sinking into the sea inside a verdigris ring.
    The camera looks along the texture's diagonal, so it is drawn turned."""
    rnd = random.Random(2521)
    S = 64
    c = Canvas(S)
    n1, n2 = value_noise(S, S, 16, rnd), value_noise(S, S, 4, rnd)
    ochre = [(0.0, (70, 46, 16)), (0.5, (150, 106, 40)), (1.0, (214, 172, 84))]
    verd = [(0.0, (10, 30, 34)), (0.5, (30, 82, 84)), (1.0, (76, 138, 140))]
    def sample(x, y, fx, fy):
        dx, dy = fx - 31.5, fy - 31.5
        across, down = (dx - dy) * 0.7071, (dx + dy) * 0.7071    # as seen on screen
        r = math.hypot(dx, dy)
        v = 0.62 + (n1[y * S + x] - 0.5) * 0.10 + (n2[y * S + x] - 0.5) * 0.06
        col = ramp(STONE, v)                                     # the same stone as the trim round it
        swell = down + 2.0 * math.sin(across * 0.36)
        edge = min(x, S - 1 - x, y, S - 1 - y)
        if r >= 31.0:
            if edge == 0 or (r > 33.0 and (x in (31, 32) or y in (31, 32))):
                col = ramp(STONE, 0.14)                          # joints: the seal spans four slabs
        elif 24.5 <= r < 29.5:
            col = ramp(verd, v - 0.05)
            if int((math.atan2(dy, dx) + math.pi) * 8 / math.pi) % 2 and 26.0 <= r < 28.0:
                col = ramp(ochre, v)                             # studs round the ring
        elif 22.5 <= r < 24.5 or 29.5 <= r < 31.0:
            col = ramp(STONE, 0.12)
        elif swell > 2.0:                                        # the sea, in bands
            col = ramp(verd, v - 0.32) if (swell - 2.0) % 7.0 < 3.0 else ramp(verd, v + 0.04)
            if r < 10.5 and (swell - 2.0) % 7.0 >= 3.0:
                col = ramp(ochre, v - 0.22)                      # the sun, seen under it
        elif r < 10.5:
            col = ramp(ochre, v - 0.04)
        elif r < 12.5:
            col = ramp(STONE, 0.14)
        elif r < 21.0:                                           # five rays above the water
            a = math.atan2(-down, across)
            off = abs((a / (math.pi / 4)) - round(a / (math.pi / 4))) * (math.pi / 4)
            if off * r < 3.6 * (1.0 - (r - 12.5) / 10.0):
                col = ramp(ochre, v - 0.08)
        return col

    for y in range(S):
        for x in range(S):
            # Two by two samples, so every ring edge gets an in-between colour.
            got = [sample(x, y, x + ox, y + oy) for ox in (-0.25, 0.25) for oy in (-0.25, 0.25)]
            c.put(x, y, tuple(sum(g[i] for g in got) / 4.0 for i in range(3)))
    weather(c, rnd, n1, n2, moss=0.15, salt=25, cracks=3)
    c.save(path)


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


def tex_art(out_dir):
    """Authored character sheets (meshlib.ART_TEXTURES). Each tools/art_*.py
    module lists SHEETS = {name: (width, height, fn)}; fn(x, y) returns the
    grey level 0..255 of one texel. Sheets are converted to I4 (16 levels)
    and must fit the 4 KB texture memory: at most 64x64."""
    import art_foes
    import art_hero
    import art_prior
    import meshlib
    sheets = {}
    for mod in (art_hero, art_foes, art_prior):
        sheets.update(mod.SHEETS)
    for name in meshlib.ART_TEXTURES:
        w, h, fn = sheets[name]
        assert w in (16, 32, 64) and h in (16, 32, 64), name
        g = Grey(w, h, 0)
        for y in range(h):
            for x in range(w):
                g.set(x, y, fn(x, y))
        g.save(os.path.join(out_dir, 'tx_%s.png' % name))


# ---- Icons --------------------------------------------------------------------
# 16x16, drawn as ASCII: '#' bright, '+' mid, '.' dark outline, ' ' clear.

ICONS = {
    # The four skill glyphs: 14x14 in colour, clear in the top-left corner where
    # the button letter sits. Each also gets a grey "_off" twin.
    'icon_sweep': [             # a ring of fire, open where it has yet to sweep
        "                ",
        "         .      ",
        "       ..y.     ",
        "       oooy. .  ",
        "        .yooy.  ",
        "          .yoo. ",
        " ..    ..  .ooy.",
        " .y.  .yy.  .oo.",
        " .oy. .yy.  .oo.",
        " .oo.  ..   .oy.",
        " .ooy.     .yo. ",
        "  .ooy.. ..yoo. ",
        "  ..oooyyyooo.  ",
        "    ..ooooo..   ",
        "      .....     ",
        "                ",
    ],
    'icon_lance': [             # a fire spear in flight
        "                ",
        "         ...... ",
        "         .yy##. ",
        "          .y##. ",
        "         .yoy#. ",
        "        .tooyy. ",
        "       .tb..o.  ",
        "      .tb.  .   ",
        "     .tb.       ",
        "    .tb.        ",
        "  ..tb.         ",
        " .oob.          ",
        " .yoo.          ",
        " .yy..          ",
        " ....           ",
        "                ",
    ],
    'icon_dodge': [             # a boot at a run
        "                ",
        "         ...... ",
        "         .tttt. ",
        "         .bbbb. ",
        "         .tbbb. ",
        "         .tbbb. ",
        "         .tbbb. ",
        "  ..... ..tbbb. ",
        "  .sss. .tbbbb..",
        "   .....tbbbbbb.",
        "  .ssss.bbbbbbb.",
        "   .....+++++++.",
        "    .ss.++.++++.",
        "    ............",
        "                ",
        "                ",
    ],
    'icon_potion': [            # the flask, to the right of its letter and count
        "                ",
        "          ....  ",
        "          .tt.  ",
        "          .bb.  ",
        "         ..##.. ",
        "          .##.  ",
        "         .#++#. ",
        "        .#++++#.",
        "        .pppppp.",
        "        .prrrrr.",
        "        .prrrrr.",
        "        .prrrrr.",
        "        .rrrrrr.",
        "         .rrrr. ",
        "          ....  ",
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


ICON_INK = {
    '#': (255, 255, 255), '+': (150, 150, 150), '.': (16, 14, 18),
    'o': (244, 124, 32), 'y': (255, 214, 96), 'r': (214, 44, 44), 'p': (255, 138, 124),
    'b': (168, 104, 56), 't': (232, 178, 112), 's': (196, 208, 232),
}


def write_icon(path, rows, off=False):
    """`off` writes the same glyph in dim greys, for a skill that cannot be used."""
    px = []
    for row in rows:
        assert len(row) in (16, 32), (path, row)
        for ch in row:
            if ch == ' ':
                px += [0, 0, 0, 0]
                continue
            c = ICON_INK[ch]
            if off and ch != '.':
                g = int((c[0] * 3 + c[1] * 5 + c[2] * 2) / 10 * 0.35) + 44
                c = (g, g, g + 8)
            px += [c[0], c[1], c[2], 255]
    write_png(path, len(rows[0]), len(rows), px, 4)


# ---- HUD plates ----------------------------------------------------------------
# The parts of the overlay that never change, baked into CI4 sprites (16 colours
# at most) so that they cost one blit instead of dozens of rectangles. The layout
# numbers are mirrored in src/n64/hud.c.

HUD_OUTLINE, HUD_PLATE, HUD_LIT, HUD_DARK = (4, 3, 6), (13, 11, 17), (128, 120, 112), (62, 56, 58)
HUD_BRASS, HUD_SHINE, HUD_EDGE = (150, 122, 78), (232, 216, 170), (96, 88, 76)


class HudImage:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.px = [0] * (w * h * 4)

    def fill(self, x0, y0, x1, y1, c):
        for y in range(y0, y1):
            for x in range(x0, x1):
                self.px[(y * self.w + x) * 4:(y * self.w + x) * 4 + 4] = [c[0], c[1], c[2], 255]

    def box(self, x0, y0, x1, y1, c):
        self.fill(x0, y0, x1, y0 + 1, c)
        self.fill(x0, y1 - 1, x1, y1, c)
        self.fill(x0, y0, x0 + 1, y1, c)
        self.fill(x1 - 1, y0, x1, y1, c)

    def stamp(self, x, y, rows, ink):
        for j, row in enumerate(rows):
            for i, ch in enumerate(row):
                if ch != ' ':
                    self.fill(x + i, y + j, x + i + 1, y + j + 1, ink[ch])

    def frame(self):
        """The iron frame with brass studs that every HUD plate shares."""
        w, h = self.w, self.h
        self.fill(0, 0, w, h, HUD_PLATE)
        self.box(0, 0, w, h, HUD_OUTLINE)
        self.fill(1, 1, w - 1, 3, HUD_LIT)
        self.fill(1, 3, 3, h - 1, HUD_LIT)
        self.fill(3, h - 3, w - 1, h - 1, HUD_DARK)
        self.fill(w - 3, 3, w - 1, h - 3, HUD_DARK)

    def studs(self):
        for x in (0, self.w - 5):
            for y in (0, self.h - 5):
                self.fill(x, y, x + 5, y + 5, HUD_OUTLINE)
                self.fill(x + 1, y + 1, x + 4, y + 4, HUD_BRASS)
                self.fill(x + 1, y + 1, x + 3, y + 2, HUD_SHINE)

    def save(self, path):
        write_png(path, self.w, self.h, self.px, 4)


def write_hud_plates(out):
    # The hero's plate: level well, then a marked socket each for health, Ember
    # and experience.
    v = HudImage(110, 36)
    v.frame()
    v.box(3, 3, 107, 33, HUD_DARK)
    v.fill(5, 5, 22, 31, (38, 30, 22))
    v.box(5, 5, 22, 31, HUD_BRASS)
    violet = (172, 164, 248)
    v.stamp(24, 7, [" ## ## ", "#++#+##", "#+#####", "#######", " ##### ", "  ###  ", "   #   "],
            {'#': (214, 44, 44), '+': (255, 138, 124)})
    v.stamp(25, 18, ["  #  ", "  ## ", " ### ", "##+##", "#+++#", "#+++#", " ### "],
            {'#': (244, 124, 32), '+': (255, 214, 96)})
    v.stamp(24, 25, ["#   # ### ", "#   # #  #", " # #  #  #", "  #   ### ", " # #  #   ", "#   # #   ",
                     "#   # #   "], {'#': violet})
    for x0, y0, x1, y1 in ((33, 4, 105, 17), (33, 19, 85, 26), (33, 27, 105, 32)):
        v.fill(x0, y0, x1, y1, HUD_OUTLINE)
        v.box(x0, y0, x1, y1, HUD_EDGE)
    for i in range(1, 10):                      # tenths, ticked over the XP socket
        v.fill(33 + 7 * i, 27, 34 + 7 * i, 28, HUD_SHINE)
    v.studs()
    v.save(os.path.join(out, 'hud_vitals.png'))

    # The boss bar: the same frame round one long channel.
    b = HudImage(170, 16)
    b.frame()
    b.fill(4, 3, 166, 13, HUD_OUTLINE)
    b.studs()
    b.save(os.path.join(out, 'hud_boss.png'))


# ---- Fonts ----------------------------------------------------------------------
#
# Three original faces, each drawn at the size it is shown:
#   small  9 px capitals, two-pixel stems: body text and numbers.
#   big    14 px capitals, hand-placed pixels: broad-nib stress (thick left
#          stems, thinner right), wedge serifs and half-tone curve pixels.
#   title  28 px capitals, outlines rasterised here with anti-aliasing. mkfont
#          needs each glyph cell to fit texture memory: 32 x 32 at most.
# In the art, '#' is ink and '+' is a half-tone pixel. "4:" starts a glyph four
# rows down; missing rows at the bottom are blank. Rows are separated by spaces.

# 9 px capitals on rows 0-8 with two-pixel stems, x-height from row 2, rows
# 9-10 hang below the line. Drawn to be read on a television from a sofa.
SMALL_ART = {
    '!': '## ## ## ## ## ## .. ## ##',
    '"': '##.## ##.## #..#.',
    '#': '1:.##.##. .##.##. ####### .##.##. ####### .##.##. .##.##.',
    '$': '..##.. .##### ##.... ##.... .####. ....## ....## #####. ..##..',
    '%': '##..## ##..## ...##. ...##. ..##.. .##... .##... ##..## ##..##',
    '&': '.###.. ##.##. ##.##. .###.. .##... ####.# ##.### ##..#. .###.#',
    "'": '## ## ##',
    '(': '..## .##. ##.. ##.. ##.. ##.. ##.. .##. ..##',
    ')': '##.. .##. ..## ..## ..## ..## ..## .##. ##..',
    '*': '2:..##.. ###### .####. ###### ..##..',
    '+': '2:..##.. ..##.. ###### ###### ..##.. ..##..',
    ',': '7:## ## .# #.',
    '-': '4:#### ####',
    '.': '7:## ##',
    '/': '....## ....## ...##. ...##. ..##.. .##... .##... ##.... ##....',
    '0': '.####. ##..## ##..## ##.### ###.## ##..## ##..## ##..## .####.',
    '1': '..##.. .###.. ..##.. ..##.. ..##.. ..##.. ..##.. ..##.. ######',
    '2': '.####. ##..## ....## ....## ...##. ..##.. .##... ##.... ######',
    '3': '.####. ##..## ....## ....## ..###. ....## ....## ##..## .####.',
    '4': '...##. ..###. .####. ##.##. ##.##. ##.##. ###### ...##. ...##.',
    '5': '###### ##.... ##.... #####. ....## ....## ....## ##..## .####.',
    '6': '..###. .##... ##.... #####. ##..## ##..## ##..## ##..## .####.',
    '7': '###### ....## ....## ...##. ...##. ..##.. ..##.. ..##.. ..##..',
    '8': '.####. ##..## ##..## ##..## .####. ##..## ##..## ##..## .####.',
    '9': '.####. ##..## ##..## ##..## .##### ....## ....## ...##. .###..',
    ':': '2:## ## .. .. .. ## ##',
    ';': '2:## ## .. .. .. ## ## .# #.',
    '<': '1:...## ..##. .##.. ##... .##.. ..##. ...##',
    '=': '3:##### ##### ..... ##### #####',
    '>': '1:##... .##.. ..##. ...## ..##. .##.. ##...',
    '?': '.####. ##..## ....## ...##. ..##.. ..##.. ...... ..##.. ..##..',
    '@': '1:.#####. ##...## ##.#### ##.#.## ##.#### ##..... .#####.',
    'A': '..##.. .####. ##..## ##..## ##..## ###### ##..## ##..## ##..##',
    'B': '#####. ##..## ##..## ##..## #####. ##..## ##..## ##..## #####.',
    'C': '.####. ##..## ##.... ##.... ##.... ##.... ##.... ##..## .####.',
    'D': '####.. ##.##. ##..## ##..## ##..## ##..## ##..## ##.##. ####..',
    'E': '###### ##.... ##.... ##.... #####. ##.... ##.... ##.... ######',
    'F': '###### ##.... ##.... ##.... #####. ##.... ##.... ##.... ##....',
    'G': '.####. ##..## ##.... ##.... ##.### ##..## ##..## ##..## .#####',
    'H': '##..## ##..## ##..## ##..## ###### ##..## ##..## ##..## ##..##',
    'I': '#### .##. .##. .##. .##. .##. .##. .##. ####',
    'J': '..#### ....## ....## ....## ....## ....## ##..## ##..## .####.',
    'K': '##..## ##..## ##.##. ####.. ###... ####.. ##.##. ##..## ##..##',
    'L': '##.... ##.... ##.... ##.... ##.... ##.... ##.... ##.... ######',
    'M': '##....## ###..### ######## ##.##.## ##.##.## ##....## ##....## ##....## ##....##',
    'N': '##..## ###.## ###.## ###### ##.### ##.### ##..## ##..## ##..##',
    'O': '.####. ##..## ##..## ##..## ##..## ##..## ##..## ##..## .####.',
    'P': '#####. ##..## ##..## ##..## #####. ##.... ##.... ##.... ##....',
    'Q': '.####. ##..## ##..## ##..## ##..## ##..## ##.### ##.##. .##.##',
    'R': '#####. ##..## ##..## ##..## #####. ####.. ##.##. ##..## ##..##',
    'S': '.####. ##..## ##.... ###... .####. ...### ....## ##..## .####.',
    'T': '###### ..##.. ..##.. ..##.. ..##.. ..##.. ..##.. ..##.. ..##..',
    'U': '##..## ##..## ##..## ##..## ##..## ##..## ##..## ##..## .####.',
    'V': '##..## ##..## ##..## ##..## ##..## ##..## .####. .####. ..##..',
    'W': '##....## ##....## ##....## ##....## ##.##.## ##.##.## ######## ###..### ##....##',
    'X': '##..## ##..## .####. ..##.. ..##.. ..##.. .####. ##..## ##..##',
    'Y': '##..## ##..## ##..## .####. ..##.. ..##.. ..##.. ..##.. ..##..',
    'Z': '###### ....## ...##. ...##. ..##.. .##... .##... ##.... ######',
    '[': '#### ##.. ##.. ##.. ##.. ##.. ##.. ##.. ####',
    '\\': '##.... ##.... .##... .##... ..##.. ...##. ...##. ....## ....##',
    ']': '#### ..## ..## ..## ..## ..## ..## ..## ####',
    '^': '..##.. .####. ##..##',
    '_': '10:######',
    '`': '##. .##',
    'a': '2:.####. ....## .##### ##..## ##..## ##..## .#####',
    'b': '##.... ##.... #####. ##..## ##..## ##..## ##..## ##..## #####.',
    'c': '2:.#### ##..# ##... ##... ##... ##..# .####',
    'd': '....## ....## .##### ##..## ##..## ##..## ##..## ##..## .#####',
    'e': '2:.####. ##..## ##..## ###### ##.... ##..## .####.',
    'f': '..### .##.. ##### .##.. .##.. .##.. .##.. .##.. .##..',
    'g': '2:.##### ##..## ##..## ##..## ##..## ##..## .##### ....## .####.',
    'h': '##.... ##.... #####. ##..## ##..## ##..## ##..## ##..## ##..##',
    'i': '## ## .. ## ## ## ## ## ##',
    'j': '..## ..## .... ..## ..## ..## ..## ..## ..## ..## ###.',
    'k': '##.... ##.... ##..## ##.##. ####.. ###... ####.. ##.##. ##..##',
    'l': '##. ##. ##. ##. ##. ##. ##. ##. .##',
    'm': '2:#######. ##.##.## ##.##.## ##.##.## ##.##.## ##.##.## ##.##.##',
    'n': '2:#####. ##..## ##..## ##..## ##..## ##..## ##..##',
    'o': '2:.####. ##..## ##..## ##..## ##..## ##..## .####.',
    'p': '2:#####. ##..## ##..## ##..## ##..## ##..## #####. ##.... ##....',
    'q': '2:.##### ##..## ##..## ##..## ##..## ##..## .##### ....## ....##',
    'r': '2:##.## ####. ###.. ##... ##... ##... ##...',
    's': '2:.#### ##... ##... .###. ...## ...## ####.',
    't': '1:.##.. .##.. ##### .##.. .##.. .##.. .##.. ..###',
    'u': '2:##..## ##..## ##..## ##..## ##..## ##..## .#####',
    'v': '2:##..## ##..## ##..## ##..## .####. .####. ..##..',
    'w': '2:##....## ##....## ##.##.## ##.##.## ##.##.## ######## .##..##.',
    'x': '2:##..## ##..## .####. ..##.. .####. ##..## ##..##',
    'y': '2:##..## ##..## ##..## ##..## ##..## ##..## .##### ....## .####.',
    'z': '2:###### ....## ...##. ..##.. .##... ##.... ######',
    '{': '..## .##. .##. .##. ##.. .##. .##. .##. ..##',
    '|': '## ## ## ## ## ## ## ## ## ## ##',
    '}': '##.. .##. .##. .##. ..## .##. .##. .##. ##..',
    '~': '4:.##..## ##..##.',
}

# 14 px capitals on rows 0-13, x-height from row 4, rows 14-17 hang below.
BIG_ART = {
    '!': "### ### ### ### ### +#+ +#+ .#. .#. ... ... +#+ ### +#+",
    '"': "##.## ##.## #+.#+ #..#.",
    '#': "1:..##..## ..##..## ..##..## ######### ######### .##..##. .##..##. ######### ######### ##..##.. ##..##.. ##..##..",
    '$': "...##... ...##... .######+ ###..+## ##...... ###..... .#####+. ..+##### .....+## ......## ##+..+## +######. ...##... ...##...",
    '%': ".+##+....## ##..##..+#+ ##..##..##. ##..##.+#+. .+##+..##.. ......+#+.. .....+#+... .....##.... ....+#+.... ...+#+.+##+. ...##.##..## ..+#+.##..## .+#+..##..## .##....+##+.",
    '&': "..+###+... .+##..##.. .##+..##.. .##+..##.. .+##.##... ..+###.... ..+##+.... .#####..### ###+##+.##. ##..+##+#+. ##...+###.. ##....###.. +##..+####+ .+####+.+##",
    "'": "## ## #+ #.",
    '(': "...+## ..+#+. ..##.. .+##.. .##+.. ###... ###... ###... ###... .##+.. .+##.. ..##.. ..+#+. ...+##",
    ')': "##+... .+#+.. ..##.. ..##+. ..+##. ...### ...### ...### ...### ..+##. ..##+. ..##.. .+#+.. ##+...",
    '*': "1:...##... ##.##.## +######+ ..####.. +######+ ##.##.## ...##...",
    '+': "3:...##... ...##... ...##... ######## ######## ...##... ...##... ...##...",
    ',': "11:+#+ ### +## .#+ #+.",
    '-': "7:###### ######",
    '.': "11:+#+ ### +#+",
    '/': "......## .....+#+ .....##. .....##. ....+#+. ....##.. ....##.. ...+#+.. ...##... ..+#+... ..##.... ..##.... .+#+.... .##.....",
    '0': "..+###+.. .###+###. +##...+#+ ###....## ###....## ###....## ###....## ###....## ###....## ###....## ###....## +##...+#+ .###+###. ..+###+..",
    '1': "....+##.. ..+####.. .#+.###.. ....###.. ....###.. ....###.. ....###.. ....###.. ....###.. ....###.. ....###.. ....###.. ...+###+. .#######.",
    '2': "..+####.. .##++###. ##....+## ##.....## .......## ......+##. ......##+. .....##+.. ....##+... ...##+.... ..##+..... .##+.....# .######### #########",
    '3': ".+#####.. ##+..+##. ......### ......### ......##+ .....+#+. ..####+.. ....+###. ......+## .......## .......## ##....+## ###..+##. .+####+..",
    '4': ".....+##. .....###. ....+###. ....#.##. ...##.##. ...#..##. ..##..##. .+#...##. .##...##. ##....##. ######### ######### ......##. ....+####",
    '5': ".######## .######## .##...... .##...... .##...... .######+. .##++###+ ......+## .......## .......## .......## ##....+## ###..+##. .+####+..",
    '6': "....+##+. ..+##+... .+##..... .##+..... ###...... ###+###+. ###++.### ###....## ###....## ###....## ###....## +##...+#+ .###+###. ..+###+..",
    '7': "######### ######### #+....+## #.....+#+ ......##. .....+#+. .....##.. ....+##.. ....##+.. ....##... ...+##... ...###... ...###... ...+##...",
    '8': "..+###+.. .###+###. +##...### ###...+## +##...##+ .###+##+. ..+###+.. .##++###. ###...### ##.....## ##.....## ###...+## +###+###+ ..+###+..",
    '9': "..+###+.. .###+###. +#+...##+ ##....### ##....### ##....### ##....### ###.++### .+###+### ......### .....+##. .....##+. ...+##+.. .+##+....",
    ':': "5:+#+ ### +#+ ... ... ... +#+ ### +#+",
    ';': "5:+#+ ### +#+ ... ... ... +#+ ### +## .#+ #+.",
    '<': "3:.....+## ...+##+. .+##+... ##+..... .+##+... ...+##+. .....+##",
    '=': "5:######## ######## ........ ........ ######## ########",
    '>': "3:##+..... .+##+... ...+##+. .....+## ...+##+. .+##+... ##+.....",
    '?': ".+####+. ##+..### ##....## ......## .....+#+ ....+#+. ...##+.. ...##... ...##... ........ ........ ..+#+... ..###... ..+#+...",
    '@': "1:...+####+... .+##+..+##+. .#+......+#. ##..+##+#.## ##.##..##.## ##.##..##.## ##.##.+##.#+ ##.+##+###+. +#+......... .##+.....+.. ..+######+..",
    'A': "....+##.... ....###.... ...+####... ...#+###... ..+#.+##+.. ..##..###.. ..#+..+##+. .+#....###. .########+. .##....+##+ +#+.....### ##......### ##......+##+ ####...#####",
    'B': "#######+.. +###++###. .###...### .###...### .###...##+ .###..+#+. .######+.. .###..+##. .###...+##+ .###....### .###....### .###...+##+ +###++###+. ########+..",
    'C': "...+####.# .+##++.### .###....+# +##+.....# ###....... ###....... ###....... ###....... ###....... ###....... +##+.....+ .###....+# .+###++##+ ...+####+.",
    'D': "#######+... +###+++##+. .###....##+. .###....+##+ .###.....##+ .###.....### .###.....### .###.....### .###.....### .###.....##+ .###....+##. .###....##+. +###+++##+.. #######+....",
    'E': "#########. +###++++##. .###....+#. .###.....#. .###....... .###...#... .#######... .###...#... .###....... .###....... .###......+ .###.....+# +###++++###. ##########..",
    'F': "#########. +###++++##. .###....+#. .###.....#. .###....... .###...#... .#######... .###...#... .###....... .###....... .###....... .###....... +###+..... #####.....",
    'G': "...+####.#. .+##++.###. .###....+#. +##+.....#. ###........ ###........ ###........ ###...#####. ###....+##+. ###.....##. +##+....##. .###....##. .+###++###. ...+####+..",
    'H': "#####..##### +###+..+###+ .###....###. .###....###. .###....###. .###....###. .##########. .###....###. .###....###. .###....###. .###....###. .###....###. +###+..+###+ #####..#####",
    'I': "##### +###+ .###. .###. .###. .###. .###. .###. .###. .###. .###. .###. +###+ #####",
    'J': "...##### ...+###+ ....###. ....###. ....###. ....###. ....###. ....###. ....###. ....###. ##..###. ##..##+. +#++##.. .+##+...",
    'K': "#####..####. +###+...##+. .###...+#+.. .###..+#+... .###.+#+.... .###+#+..... .######..... .###+###.... .###.+###... .###..+###.. .###...###+. .###...+###. +###+...###+ #####..#####",
    'L': "#####..... +###+..... .###...... .###...... .###...... .###...... .###...... .###...... .###...... .###...... .###.....+. .###....+#. +###++++##. #########..",
    'M': "###+......+### +###......###+ .###+....+###. .####....####. .##+#....#+##. .##.##..##.##. .##.##..##.##. .##.+#++#+.##. .##..####..##. .##..####..##. .##..+##+..##. .##...##...##. +##+..++..+##+ ####......####",
    'N': "###+...#### +###....+#+ .####....#. .####+...#. .#+###...#. .#.+##+..#. .#..###..#. .#..+##+.#. .#...###.#. .#...+##+#. .#....####. .#.....###. +#+....+##. ####....##.",
    'O': "...+####+... .+##++++##+. .###....+##. +##+.....##+ ###......+## ###.......## ###.......## ###.......## ###.......## ###......+## +##+.....##+ .###....+##. .+##++++##+. ...+####+...",
    'P': "#######+.. +###++###. .###...+##+ .###....### .###....### .###...+##+ .###..+##+. .######+... .###....... .###....... .###....... .###....... +###+...... #####......",
    'Q': "...+####+... .+##++++##+. .###....+##. +##+.....##+ ###......+## ###.......## ###.......## ###.......## ###.......## ###......+## +##+.....##+ .###.##+###. .+##++###+.. ...+######.. .......+###+ .........+##",
    'R': "#######+... +###++###.. .###...+##+ .###....### .###....##+ .###...##+. .######+... .###+##+... .###.+##+.. .###..+##+. .###...###. .###...+##+ +###+...###+ #####....###",
    'S': ".+####.# +##++### ###...+# ###....# ###+.... +####+.. .+####+. ..+####+ ....+### .....### #....### #+...##+ ###++##+ #.####+.",
    'T': "########## ##++##++## #+..##..+# #...##...# ....##.... ...###.... ...###.... ...###.... ...###.... ...###.... ...###.... ...###.... ..+###+... .######...",
    'U': "#####..#### +###+...+#+ .###.....#. .###.....#. .###.....#. .###.....#. .###.....#. .###.....#. .###.....#. .###.....#. .###.....#. .+##+...+#. ..+##++##+. ...+####+..",
    'V': "#####...#### +###+....+#+ .###+....##. .+###....#+. ..###...+#.. ..###+..##.. ..+###..#+.. ...###.+#... ...###+##... ...+####+... ....####.... ....+##+.... .....##..... .....++.....",
    'W': "####..####..### +##+..+##+..+#+ .###...##....#. .###..+##+...#. .+##+.####..+#. ..###.#+##..##. ..###.#.##..#+. ..+##+#.+##+#.. ...####..####.. ...###+..###+.. ...+##...+##... ....##....##... ....#+....#+... ....+.....+....",
    'X': "#####..#### +###+...+#+ .+##+...##. ..###+.+#+. ..+###.##.. ...+####... ....###+... ....+###... ...+#+###.. ...##.+##+. ..+#+..###. .+##...+##+ +##+....###+ ####...#####",
    'Y': "#####...#### +###+....+#+ .+##+....##. ..###+..+#+. ..+##+..##.. ...###++#+.. ...+#####... ....+##+.... .....###.... .....###.... .....###.... .....###.... ....+###+... ...#####....",
    'Z': "######### ##++++### #+....##+ #....+##. ....+##+. ....###.. ...+##+.. ..+##+... ..###.... .+##+.... +##+....# ###....+# ###++++## #########",
    '[': "##### ###++ ###.. ###.. ###.. ###.. ###.. ###.. ###.. ###.. ###.. ###.. ###++ #####",
    '\\': "##...... +#+..... .##..... .##..... .+#+.... ..##.... ..##.... ..+#+... ...##... ...+#+.. ....##.. ....##.. ....+#+. .....##.",
    ']': "##### ++### ..### ..### ..### ..### ..### ..### ..### ..### ..### ..### ++### #####",
    '^': "...##... ..+##+.. .+#++#+. .##..##. ##....##",
    '_': "15:######### #########",
    '`': "##.. +#+. .+## ..+#",
    'a': "4:.+####+. .#+..### ......### ......### .+######. +##+..##. ###...##. ###..+##. +###+###+ .+##+.+##",
    'b': ".+##..... ####..... .###..... .###..... .###+##+. .####+###. .###...+## .###....## .###....## .###....## .###....## .###...+#+ .####+##+. .##.+##+..",
    'c': "4:..+###+. .###+.## +##+...# ###..... ###..... ###..... ###..... +##+...+ .+##++#+ ..+###+.",
    'd': ".....+##. ...#####. ....+###. .....###. .+##+###. +###+###. ##+..+###. ##....###. ##....###. ##....###. ##....###. +#+...###. .+##++####. ..+##+.##.",
    'e': "4:..+###+. .##++### +##...+# ###...+# ######## ###..... ###..... +##+...+ .+##++#+ ..+###+.",
    'f': "...+##+ ..+##+# ..###.. ..###.. ######. ++###++ ..###.. ..###.. ..###.. ..###.. ..###.. ..###.. .+###+. .#####.",
    'g': "4:.+###+### +##++###. ###...##. ###...##. +##..+#+. .+###+... .##...... .+######+. ..++++### .......## ##....+#+ +##++##+. .+####+..",
    'h': ".+##..... ####..... .###..... .###..... .###+##+. .####+###. .###...##. .###...##. .###...##. .###...##. .###...##. .###...##. +###+.+##+ ####..####",
    'i': ".+#+. .###. .+#+. ..... +##.. ####. .###. .###. .###. .###. .###. .###. +###+ #####",
    'j': "....+#+ ....### ....+#+ ....... ...+##. ...###. ....##. ....##. ....##. ....##. ....##. ....##. ....##. ....##. ....##. ##.+#+. +###+..",
    'k': ".+##...... ####...... .###...... .###...... .###..###. .###..+#+. .###..#+.. .###.#+... .#####.... .###+##... .###.+##.. .###..###. +###+..##+ ####..####",
    'l': ".+##. ####. .###. .###. .###. .###. .###. .###. .###. .###. .###. .###. .+##+ ..+##",
    'm': "4:+##+##+.+##+. ####+######## .###..###..## .###..###..## .###..##+..## .###..##+..## .###..##+..## .###..##+..## +###+.###+.#+# ####.####.####",
    'n': "4:+##+##+. ####+###. .###...## .###...## .###...## .###...## .###...## .###...## +###+.+##+ ####..####",
    'o': "4:..+###+.. .###+###. +##+..+## ###....## ###....## ###....## ###....## +##+..+#+ .+##+##+. ..+###+..",
    'p': "4:+##+##+. ####+###. .###..+## .###...## .###...## .###...## .###...## .###..+#+ .####+#+. .###+#+.. .###..... .###..... +###+.... #####....",
    'q': "4:..+##+#+ .###+### +##+..## ###...## ###...## ###...## ###...## +##+..## .+##+### ..+##+## ......## ......## .....+##+ .....####",
    'r': "4:+##+.## ####+## .#####+ .###... .###... .###... .###... .###... +###+.. #####..",
    's': "4:.+###+# +##+### ###..+# ###+... .####+. ..+###+ ....### #+..+## ###+##+ #+###+.",
    't': "1:..+#... ..##... .+##... ######. ++###++ .###... .###... .###... .###... .###... .###..+ .+##++# ..+###.",
    'u': "4:+##..+##. ####.####. .##+..###. .##+..###. .##+..###. .##+..###. .##+..###. .##+..###. .+##++####+ ..+##+.+##",
    'v': "4:####..### +##+..+#+ .###...#. .###..+#. ..###.#+. ..###+#.. ..+###+.. ...###... ...+#+... ....#....",
    'w': "4:####.###..### +##+.+##..+#+ .##+..##...#. .###.+##+.+#. ..##.#+##.#+. ..##+#.##.#.. ..+###.+###+. ...##+..##+.. ...+#...+#... ....+....+...",
    'x': "4:####.#### +###..+#+ .+##+.#+. ..+###+.. ...###... ...+##+.. ..+#+##+. .+#.+###. +#+..+##+ ####.####",
    'y': "4:####..### +##+..+#+ .###...#. .###..+#. ..###.#+. ..+##+#.. ...####.. ...+##+.. ....##... ....#+... ...+#.... .#+#+.... .###..... .+#+.....",
    'z': "4:######## ##++###+ #+..+##. ....##+. ...+##.. ..+##... ..##+... .##+..+# +###++## ########",
    '{': "...+## ..##+. ..##.. ..##.. ..##.. ..##.. ##+... ##+... ..##.. ..##.. ..##.. ..##.. ..##+. ...+##",
    '|': "## ## ## ## ## ## ## ## ## ## ## ## ## ##",
    '}': "##+... .+##.. ..##.. ..##.. ..##.. ..##.. ...+## ...+## ..##.. ..##.. ..##.. ..##.. .+##.. ##+...",
    '~': "6:.+##+..## ##++##+## ##..+##+.",
}

FACES = {  # name: (art, capital height, rows below the line, word space)
    'small': (SMALL_ART, 9, 2, 4),
    'big': (BIG_ART, 14, 4, 5),
}


def art_glyph(face, code):
    """A hand-drawn glyph as rows of coverage 0, 0.5 or 1, all rows one width."""
    art_set, cap, descent, space = FACES[face]
    ch = chr(code)
    if ch == ' ':
        return [[0] * space for _ in range(cap + descent)]
    art = art_set[ch]
    top = 0
    if ':' in art[:3] and art[:art.index(':')].isdigit():
        top, art = int(art[:art.index(':')]), art[art.index(':') + 1:]
    rows = [''] * top + art.split(' ')
    assert len(rows) <= cap + descent, ch
    rows += [''] * (cap + descent - len(rows))
    w = max(len(r) for r in rows)
    rows = [r.ljust(w, '.') for r in rows]
    used = [i for i in range(w) if any(r[i] in '#+' for r in rows)]
    lo, hi = used[0], used[-1] + 1
    if ch.isdigit():                       # digits stay fixed-width so numbers align
        lo, hi = 0, 6 if face == 'small' else 10
        rows = [r.ljust(hi, '.') for r in rows]
    value = {'.': 0.0, '#': 1.0, '+': 0.5}
    return [[value[c] for c in r[lo:hi]] for r in rows]


# ---- Title face: shapes in pixels, x from the left of the letter, y 0..28 -------
# (only the Q's tail hangs lower, to 30)

def _rect(x0, y0, x1, y1):
    return [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]


def _stem(x, w=6, y0=0, y1=28, top=True, foot=True):
    """A heavy upright with wedge serifs; the head serif is cut like a pen stroke."""
    p = []
    if top:
        p += [(x - 3, y0 + 3.5), (x - 1, y0), (x + w + 3, y0), (x + w + 3, y0 + 1), (x + w, y0 + 4)]
    else:
        p += [(x, y0), (x + w, y0)]
    if foot:
        p += [(x + w, y1 - 4), (x + w + 3, y1 - 1.5), (x + w + 3, y1), (x - 3, y1), (x - 3, y1 - 1.5), (x, y1 - 4)]
    else:
        p += [(x + w, y1), (x, y1)]
    if top:
        p += [(x, y0 + 4)]
    return p


def _arc(cx, cy, rx, ry, a0, a1, tx=6.0, ty=3.5, shift=0.0):
    """Part of an elliptical ring; angles in degrees, clockwise from three o'clock."""
    n = max(4, int(abs(a1 - a0) / 6))
    angles = [math.radians(a0 + (a1 - a0) * i / n) for i in range(n + 1)]
    outer = [(cx + rx * math.cos(a), cy + ry * math.sin(a)) for a in angles]
    inner = [(cx + shift + (rx - tx) * math.cos(a), cy + (ry - ty) * math.sin(a)) for a in angles]
    return outer + inner[::-1]


def _line(x0, y0, x1, y1, w):
    """A slanted stroke `w` wide measured across, with level ends."""
    return [(x0, y0), (x0 + w, y0), (x1 + w, y1), (x1, y1)]


def _beak(x, y, down=True, h=7.0):
    """The hooked terminal on an arm, ending at x."""
    s = 1 if down else -1
    return [(x - 6, y), (x, y), (x + 0.5, y + s * h), (x - 1.5, y + s * h), (x - 3, y + s * 3.5)]


def _title_shapes(ch):
    """(advance width, list of polygons) for one capital."""
    if ch == 'A':
        return 25, [_line(9.5, 0, 0.5, 28, 3.5), _line(9.5, 0, 17.5, 28, 7), _rect(5, 17.5, 18, 20.5),
                    _rect(-0.5, 26.5, 7, 28), _rect(15, 26.5, 27, 28), [(7, 1.5), (10, 0), (16.5, 0), (13, 3)]]
    if ch == 'B':
        return 21, [_stem(3), _rect(8, 0, 12, 3), _rect(8, 12.5, 12, 15.5), _rect(8, 25, 12, 28),
                    _arc(11.5, 7.75, 8.5, 7.75, -90, 90, 5.5, 3), _arc(12, 20.25, 10, 7.75, -90, 90, 6, 3)]
    if ch == 'C':
        return 22, [_arc(13, 14, 13, 14.3, 48, 312, 6.5, 3.5, 0.5), _beak(22.5, 1.5, True, 8),
                    _beak(22.5, 26.5, False, 7)]
    if ch == 'D':
        return 23, [_stem(3), _rect(8, 0, 11, 3), _rect(8, 25, 11, 28), _arc(10.5, 14, 13.5, 14, -90, 90, 7, 3)]
    if ch == 'E':
        return 20, [_stem(3), _rect(8, 0, 19, 3), _rect(8, 12.5, 15, 15.5), _rect(8, 25, 19, 28),
                    _beak(20, 0.5, True, 8), _beak(20.5, 27.5, False, 8),
                    [(14, 9), (16, 9), (16, 19), (14, 19), (12, 14)]]
    if ch == 'F':
        return 19, [_stem(3), _rect(8, 0, 18, 3), _rect(8, 12.5, 14, 15.5), _beak(19, 0.5, True, 8),
                    [(13, 9), (15, 9), (15, 19), (13, 19), (11, 14)]]
    if ch == 'G':
        return 24, [_arc(13, 14, 13, 14.3, 40, 312, 6.5, 3.5, 0.5), _beak(22.5, 1.5, True, 8),
                    _rect(17, 16, 23, 26), [(13, 16), (25, 16), (25, 17.5), (23, 19), (15, 19)]]
    if ch == 'H':
        return 24, [_stem(3), _stem(17, 5), _rect(8, 12.5, 18, 15.5)]
    if ch == 'I':
        return 12, [_stem(3)]
    if ch == 'J':
        return 15, [_stem(6, 6, 0, 21, True, False), _arc(3.5, 20, 8.5, 8, 0, 130, 6, 3)]
    if ch == 'K':
        return 23, [_stem(3), _line(17, 0, 7, 16, 4), _line(8, 11, 16, 28, 7), _rect(14, 0, 24, 1.5),
                    _rect(14, 26.5, 25, 28)]
    if ch == 'L':
        return 19, [_stem(3), _rect(8, 25, 18, 28), _beak(19, 27.5, False, 10)]
    if ch == 'M':
        return 28, [_stem(3, 3.5, foot=True), _stem(19, 6), _line(3, 0, 11, 25, 7), _line(18, 0, 11, 25, 3.5)]
    if ch == 'N':
        return 25, [_stem(3, 3.5), _stem(19.5, 3.5, foot=False), _line(3, 0, 16, 28, 7)]
    if ch == 'O':
        return 26, [_arc(13, 14, 13, 14.3, -90, 90, 6.5, 3.5), _arc(13, 14, 13, 14.3, 90, 270, 6.5, 3.5)]
    if ch == 'P':
        return 21, [_stem(3), _rect(8, 0, 12, 3), _rect(8, 14, 12, 17), _arc(11.5, 8.5, 10, 8.5, -90, 90, 6, 3)]
    if ch == 'Q':
        return 27, [_arc(13, 14, 13, 14.3, -90, 90, 6.5, 3.5), _arc(13, 14, 13, 14.3, 90, 270, 6.5, 3.5),
                    [(10, 22), (17, 22), (22, 27), (27, 27.5), (27, 29.5), (19, 30), (15, 27.5)]]
    if ch == 'R':
        return 24, [_stem(3), _rect(8, 0, 12, 3), _rect(8, 13, 12, 16), _arc(11.5, 8, 10, 8, -90, 90, 6, 3),
                    [(9, 14.5), (16, 14.5), (22, 25), (25.5, 26), (25.5, 28), (17.5, 28)]]
    if ch == 'S':
        return 19, [_arc(9.5, 7.6, 9, 7.6, 90, 325, 6, 3.2, 0.3), _arc(9, 20.4, 9.5, 7.6, -90, 145, 6, 3.2, -0.3),
                    _beak(18, 1, True, 8),
                    [(0, 19), (2, 19), (3.5, 23.5), (7, 26), (4, 28), (0.5, 28)]]
    if ch == 'T':
        return 23, [_stem(8.5, 6, 0, 28, False, True), _rect(1, 0, 22, 3),
                    [(0, 0), (6, 0), (2.5, 4), (2, 9), (0, 9)], [(23, 0), (17, 0), (20.5, 4), (21, 9), (23, 9)]]
    if ch == 'U':
        return 24, [_stem(3, 6, 0, 18, True, False), _stem(18.5, 3.5, 0, 18, True, False),
                    _arc(12.5, 17, 9.5, 11.3, 0, 180, 6, 3.3, 1.2)]
    if ch == 'V':
        return 24, [_line(0, 0, 9, 28, 7), _line(20, 0, 10.5, 28, 3.5), _rect(-2, 0, 10, 1.5),
                    _rect(17, 0, 26, 1.5)]
    if ch == 'W':
        return 28, [_line(0, 0, 5.5, 28, 5.5), _line(12, 0, 7, 28, 3), _line(11, 0, 16.5, 28, 5.5),
                    _line(23.5, 0, 18, 28, 3), _rect(-1, 0, 7, 1.5), _rect(10, 0, 17, 1.5), _rect(21, 0, 27, 1.5)]
    if ch == 'X':
        return 24, [_line(1, 0, 17, 28, 7), _line(19, 0, 2, 28, 3.5), _rect(-1, 0, 10, 1.5),
                    _rect(16, 0, 25, 1.5), _rect(-1, 26.5, 8, 28), _rect(14, 26.5, 26, 28)]
    if ch == 'Y':
        return 23, [_line(0, 0, 8, 15, 7), _line(19, 0, 11, 15, 3.5), _stem(8.5, 6, 14, 28, False, True),
                    _rect(-2, 0, 10, 1.5), _rect(16, 0, 26, 1.5)]
    if ch == 'Z':
        return 22, [_rect(2, 0, 21, 3), _rect(1, 25, 20, 28), _line(14, 2, 1, 26, 7),
                    [(1, 0), (5, 0), (2.5, 4), (2, 8.5), (0.5, 8.5)],
                    [(21, 28), (17, 28), (19.5, 24), (20, 19.5), (21.5, 19.5)]]
    raise KeyError(ch)


def _inside(poly, x, y):
    odd = False
    j = len(poly) - 1
    for i in range(len(poly)):
        ax, ay = poly[i]
        bx, by = poly[j]
        if (ay > y) != (by > y) and x < ax + (y - ay) * (bx - ax) / (by - ay):
            odd = not odd
        j = i
    return odd


def raster(polys, width, height, dx=0.0, sub=4):
    """Coverage 0..1 per pixel of the union of `polys`, shifted right by dx."""
    cov = [[0.0] * width for _ in range(height)]
    boxed = [(min(p[0] for p in s), max(p[0] for p in s), min(p[1] for p in s), max(p[1] for p in s), s)
             for s in polys]
    for py in range(height):
        for px in range(width):
            hit = 0
            for sy in range(sub):
                y = py + (sy + 0.5) / sub
                for sx in range(sub):
                    x = px - dx + (sx + 0.5) / sub
                    hit += any(x0 <= x <= x1 and y0 <= y <= y1 and _inside(s, x, y)
                               for x0, x1, y0, y1, s in boxed)
            cov[py][px] = hit / (sub * sub)
    return cov


def title_glyph(code):
    cap, descent = 28, 2
    if code == 32:
        return [[0] * 12 for _ in range(cap + descent)]
    _, polys = _title_shapes(chr(code))
    left = min(p[0] for s in polys for p in s)
    right = max(p[0] for s in polys for p in s)
    width = int(math.ceil(right - left - 0.01))
    return raster(polys, width, cap + descent, dx=-left)


# The atlas is palettised (CI4), so ink is limited to these greys. The text
# style multiplies them, which keeps the shading in every colour.
FONT_GREYS = [10, 56, 92, 124, 150, 172, 192, 208, 222, 234, 245, 255]


def write_font(out_dir, name, face, codes):
    """Writes NAME.png + NAME.fnt (BMFont text format) for mkfont."""
    scale = {'small': 1, 'big': 2, 'title': 4}[face]
    glyphs = {code: title_glyph(code) if face == 'title' else art_glyph(face, code) for code in codes}
    cap_h = 28 if face == 'title' else FACES[face][1]   # the renderer's heights and ascents depend on these
    gh = len(glyphs[codes[0]])
    cell_h = gh + 2
    atlas_w = 128 if face == 'small' else 256
    x, y, placed = 1, 1, {}
    for code in codes:
        gw = len(glyphs[code][0])
        cw = gw + 2
        if x + cw + 1 > atlas_w:
            x, y = 1, y + cell_h + 1
        placed[code] = (x, y, cw)
        x += cw + 1
    atlas_h = 1
    while atlas_h < y + cell_h + 1:
        atlas_h *= 2
    px = [0] * (atlas_w * atlas_h * 4)

    def shade(iy, top_edge):
        t = min(1.0, iy / (cap_h - 1))
        if face == 'small':
            return 255
        if face == 'big':
            return 255 - 55 * t
        if top_edge:                     # chisel light along every upper edge
            return 255
        # polished metal: bright above, a hard horizon, then light thrown back up
        return 245 - 80 * t if t < 0.55 else 140 + 170 * (t - 0.55)

    def put(xx, yy, v):
        i = (yy * atlas_w + xx) * 4
        v = min(FONT_GREYS, key=lambda g: abs(g - v))
        px[i:i + 4] = [v, v, v, 255]
    for code in codes:
        gx, gy, cw = placed[code]
        bm = glyphs[code]
        gw = cw - 2

        def cov(ix, iy):
            return bm[iy][ix] if 0 <= ix < gw and 0 <= iy < gh else 0
        for yy in range(cell_h):
            for xx in range(cw):
                ix, iy = xx - 1, yy - 1
                c = cov(ix, iy)
                if c > 0.12:
                    v = shade(iy, face == 'title' and cov(ix, iy - 1) < 0.5)
                    put(gx + xx, gy + yy, 10 + (v - 10) * c)
                    continue
                near = any(cov(ix + i, iy + j) > 0.3 for j in (-1, 0, 1) for i in (-1, 0, 1))
                if not near and face == 'title':        # a drop shadow under the large face
                    near = any(cov(ix - i, iy - j) > 0.5 for i, j in ((1, 2), (0, 2), (2, 2), (1, 3)))
                if near:
                    put(gx + xx, gy + yy, 10)
    write_png(os.path.join(out_dir, name + '.png'), atlas_w, atlas_h, px, 4)
    gap = {'small': 1, 'big': 1, 'title': 1}[face]
    lines = ['info face="%s" size=%d' % (name, cap_h),
             'common lineHeight=%d base=%d scaleW=%d scaleH=%d pages=1' % (cap_h + 2 + scale, cap_h + 1, atlas_w, atlas_h),
             'page id=0 file="%s.png"' % name,
             'chars count=%d' % len(codes)]
    for code in codes:
        gx, gy, cw = placed[code]
        if code == 32:
            space = {'small': 4, 'big': 5, 'title': 12}[face]
            lines.append('char id=32 x=0 y=0 width=%d height=1 xoffset=0 yoffset=0 xadvance=%d page=0 chnl=15'
                         % (space, space))
            continue
        lines.append('char id=%d x=%d y=%d width=%d height=%d xoffset=-1 yoffset=0 xadvance=%d page=0 chnl=15'
                     % (code, gx, gy, cw, cell_h, cw - 2 + gap))
    with open(os.path.join(out_dir, name + '.fnt'), 'w') as f:
        f.write('\n'.join(lines) + '\n')


# ---- Title crest: a flame standing over the drowning tide -----------------------

def write_emblem(path):
    w, h = 56, 24
    flame = [(28, 0), (30, 4), (34, 7), (35.5, 11), (34, 15), (30.5, 17), (25.5, 17), (22, 15), (20.5, 11),
             (22.5, 7), (23.5, 10.5), (25.5, 9), (25, 5)]
    core = [(28.5, 7), (31, 11), (31.5, 14), (29.5, 16), (26.5, 16), (25, 14), (25.5, 12), (27.5, 11)]

    def wave(y, x0, x1, amp, thick):
        pts = [(x0 + (x1 - x0) * i / 40.0, y + amp * math.sin((x0 + (x1 - x0) * i / 40.0 - 28) * math.pi / 8))
               for i in range(41)]
        taper = [thick * min(1.0, 0.25 + min(i, 40 - i) / 7.0) for i in range(41)]
        return pts + [(p[0], p[1] + t) for p, t in zip(pts, taper)][::-1]
    layers = [(raster([flame], w, h), (232, 112, 36), (255, 170, 60)),
              (raster([core], w, h), (255, 206, 96), (255, 246, 190)),
              (raster([wave(18, 4, 52, -1.2, 2.2)], w, h), (130, 214, 200), (130, 214, 200)),
              (raster([wave(21.5, 14, 42, 1.0, 1.6)], w, h), (62, 130, 130), (62, 130, 130))]
    px = [0] * (w * h * 4)
    ink = [[None] * w for _ in range(h)]
    for cov, low, high in layers:
        for y in range(h):
            for x in range(w):
                if cov[y][x] >= 0.45:
                    t = y / (h - 1)
                    ink[y][x] = tuple(int(b + (a - b) * t) for a, b in zip(low, high))
    for y in range(h):
        for x in range(w):
            c = ink[y][x]
            if c is None and any(0 <= x + i < w and 0 <= y + j < h and ink[y + j][x + i]
                                 for i, j in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                c = (14, 8, 12)
            if c:
                px[(y * w + x) * 4:(y * w + x) * 4 + 4] = [c[0], c[1], c[2], 255]
    write_png(path, w, h, px, 4)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else 'build/assets'
    os.makedirs(out, exist_ok=True)
    tex_floor_a(os.path.join(out, 'floor_a.png'))
    tex_floor_b(os.path.join(out, 'floor_b.png'))
    tex_wall_a(os.path.join(out, 'wall_a.png'))
    tex_wall_b(os.path.join(out, 'wall_b.png'))
    tex_wall_c(os.path.join(out, 'wall_c.png'))
    tex_trim(os.path.join(out, 'trim.png'))
    tex_water(os.path.join(out, 'water.png'))
    tex_seal(os.path.join(out, 'seal.png'))
    tex_details(out)
    tex_art(out)
    for name, rows in ICONS.items():
        write_icon(os.path.join(out, name + '.png'), rows)
    for name in ('icon_sweep', 'icon_lance', 'icon_dodge', 'icon_potion'):
        write_icon(os.path.join(out, name + '_off.png'), ICONS[name], off=True)
    for name in ('icon_weapon', 'icon_armor', 'icon_charm'):     # inventory detail panel
        write_icon(os.path.join(out, name + '_big.png'), epx_rows(ICONS[name]))
    ascii_all = list(range(32, 127))
    write_font(out, 'font_small', 'small', ascii_all)
    write_font(out, 'font_big', 'big', ascii_all)
    write_font(out, 'font_title', 'title', [32] + list(range(65, 91)))
    write_emblem(os.path.join(out, 'icon_emblem.png'))
    write_hud_plates(out)
    print('gen_textures: wrote 16 textures, %d icons, 3 fonts to %s' % (len(ICONS) + 3, out))


if __name__ == '__main__':
    main()
