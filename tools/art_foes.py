"""Authored texture sheets for the husk, the spitter and the brute.

Each sheet is greyscale and is multiplied by the model's vertex colours, so
white leaves a face as its vertex colour and darker texels shade it. A mesh
uses a sheet by naming it as its texture (Mesh('husk_art')) and giving explicit
UVs in texels. Sheets are stored with 16 grey levels and must be 16, 32 or 64
texels on each side.

A character is about 40 pixels tall on screen, so everything here is a big,
flat shape of strong value: sockets, rib gaps, plate seams, growth ridges.
The regions each model addresses are listed at skin() in gen_meshes.py.
"""
import math


def _n(x, y, seed=0):
    """Fixed per-texel noise, 0..1."""
    h = (x * 374761393 + y * 668265263 + seed * 2246822519) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0


def _blot(x, y, seed, cell=4):
    """Soft blotches: noise on a coarse grid, smoothly joined."""
    gx, gy = x // cell, y // cell
    tx, ty = (x % cell) / cell, (y % cell) / cell
    a = _n(gx, gy, seed) * (1 - tx) + _n(gx + 1, gy, seed) * tx
    b = _n(gx, gy + 1, seed) * (1 - tx) + _n(gx + 1, gy + 1, seed) * tx
    return a * (1 - ty) + b * ty


def _oval(x, y, cx, cy, rx, ry):
    """< 1 inside an ellipse."""
    return math.hypot((x - cx) / rx, (y - cy) / ry)


def _line(x, y, pts):
    """Distance from (x, y) to a polyline."""
    best = 99.0
    for (ax, ay), (bx, by) in zip(pts, pts[1:]):
        dx, dy = bx - ax, by - ay
        t = max(0.0, min(1.0, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy or 1)))
        best = min(best, math.hypot(x - ax - dx * t, y - ay - dy * t))
    return best


def _barnacle(x, y, cx, cy, r, v):
    """A ringed cone seen end on: dark seat, bright lip, black mouth."""
    d = math.hypot(x - cx, y - cy)
    if d < r * 0.38:
        return 60
    if d < r:
        return 255
    if d < r + 1.3:
        return 100
    return v


def husk(x, y):
    if y < 32 and x < 32:                                  # the face
        v = 240 - _blot(x, y, 1) * 26
        if 7 <= y <= 9:
            v = 255                                        # brow ridge
        if y < 4:
            v -= 60 * (1 - y / 4)
        for cx, cy in ((9.5, 15.5), (22.5, 16.0)):         # sunken sockets
            d = _oval(x, y, cx, cy, 6.0, 5.2)
            if d < 1.0:
                v = 30
            elif d < 1.3:
                v = 130
        if _oval(x, y, 16, 22, 1.7, 3.0) < 1.0:            # what is left of the nose
            v = 60
        if _oval(x, y, 16, 29.5, 7.5, 3.6) < 1.0:          # the slack jaw
            v = 35
            if y <= 27 and x % 3 != 0:
                v = 235                                    # a few teeth
        if (x < 7 or x > 24) and y > 21:
            v = min(v, 185)                                # hollow cheeks
        return v
    if y < 32:                                             # chest: ribs and a sunken belly
        u = x - 32
        side = abs(u - 15.5)
        v = 245 - _blot(x, y, 2) * 30
        if y < 3:
            v = 120                                        # under the chin
        if 4 <= y <= 20:
            band = (y - int(side * 0.35)) % 6
            if band in (0, 1) and side > 2:
                v = 85                                     # gaps between the ribs
            elif band == 2 and side > 2:
                v = 255
        if side < 1.6 and y < 22:
            v = 140                                        # breastbone
        if 21 <= y <= 23:
            v = 110 if side > 3 else 180                   # lower edge of the cage
        if _oval(u, y, 16, 28, 4.5, 3.0) < 1.0:
            v = 95                                         # burst belly
        return v
    if y < 48 and x < 32:                                  # back: spine and soaked bindings
        v = 225 - _blot(x, y, 3) * 30
        if abs(x - 15.5) < 2.0:
            v = 255 if (y % 4) < 2 else 95                 # vertebrae
        d = (x * 0.45 + y) % 9
        if d < 1.6:
            v = min(v, 100)                                # binding edges
        elif d < 3.0:
            v = 255
        return v
    if y < 48:                                             # rags: a bound waist and torn strips
        u, w = x - 32, y - 32
        v = 235 - _blot(x, y, 4) * 40
        if w < 3:
            v = 255                                        # rope belt
            if u % 4 == 0:
                v = 150
        elif w < 5:
            v = 95
        else:
            k = (u + (w > 10)) % 8
            if k == 0:
                v = 60                                     # tears
            elif k == 1:
                v = 150
            elif k == 2:
                v = 255                                    # the lit edge of a strip
        if w >= 13 and (u // 2) % 2 == 0:
            v = min(v, 110)                                # ragged hem
        return v
    if x < 32:                                             # salt-bloated skin
        v = 248 - _blot(x, y, 5) * 48 - _n(x, y, 5) * 10
        if _blot(x, y, 6, 5) > 0.72:
            v -= 60
        return v
    return 255 - _n(x, y, 7) * 12                          # bone and glow: left as coloured


def spit(x, y):
    if y < 48 and x < 48:                                  # shell, seen from above: growth ridges
        dx, dy = x - 23.5, y - 23.5
        r = math.hypot(dx, dy) + (_blot(x, y, 11, 6) - 0.5) * 2.0
        a = math.atan2(dy, dx)
        k = r % 7.0
        v = 215 + 40 * min(1.0, k / 4.0)                   # each ridge brightens to its lip
        if k > 5.2:
            v = 255
        if k < 1.4:
            v = 130                                        # groove under the next ridge
        rib = (a / (2 * math.pi) * 10 + 0.5) % 1.0
        if abs(rib - 0.5) < 0.06 and r > 7:
            v = min(v, 165)                                # radial seams
        if r < 4:
            v = 140                                        # the crown
        return v - _n(x, y, 12) * 14
    if x >= 48 and y < 16:                                 # eyes and spine tips
        return 255 - _n(x, y, 13) * 10
    if x >= 48 and y < 48:                                 # legs: jointed bands
        k = (y - 16) % 8
        v = 95 if k < 2 else 255 if k < 4 else 220
        return v - _blot(x, y, 14) * 30
    if x < 48:                                             # underside: overlapping belly plates
        k = (y - 48 + abs(x - 24) // 8) % 5
        v = 100 if k == 0 else 255 if k == 1 else 225
        if abs(x - 23.5) < 1.2:
            v = 110
        return v - _blot(x, y, 15) * 25
    k = (x - 48) % 4                                       # lips and mandibles: fluted
    v = 130 if k == 0 else 255 if k == 2 else 220
    return v - _blot(x, y, 16) * 20


def brute(x, y):
    if y < 32 and x < 32:                                  # back: overlapping plates of shell
        v = 230 - _blot(x, y, 21) * 42
        yy = y + abs(x - 15.5) * 0.35                      # plates sweep down from the spine
        k = yy % 11.0
        if k < 1.8:
            v = 70                                         # the seam under a plate
        elif k < 4.0:
            v = 255                                        # its lit edge
        if abs(x - 15.5) < 1.2:
            v = min(v, 90)
        if _line(x, y, ((3, 3), (8, 10), (6, 15), (11, 21))) < 0.9:
            v = 55                                         # a crack
        for cx, cy, r in ((25, 7, 3.2), (28, 13, 2.2), (22, 12, 1.8), (6, 26, 2.6)):
            v = _barnacle(x, y, cx, cy, r, v)
        return v
    if y < 32:                                             # chest and belly
        u = x - 32
        side = abs(u - 15.5)
        v = 235 - _blot(x, y, 22) * 40
        if 13 <= y + side * 0.25 <= 16:
            v = 65                                         # under the chest plates
        if side < 1.4 and y < 16:
            v = 85
        if y > 18 and (y % 5) == 0 and side < 10:
            v = 100                                        # belly folds
        if y < 3:
            v = 120
        if _line(u, y, ((25, 2), (21, 8), (24, 13))) < 0.9:
            v = 55
        return v
    if y < 48 and x < 32:                                  # arms and legs: split, crusted hide
        v = 232 - _blot(x, y, 23) * 55
        w = y - 32
        if 6 <= w <= 7:
            v = 85                                         # plate edge round the limb
        elif 8 <= w <= 9:
            v = 255
        if _line(x, y, ((2, 33), (7, 38), (5, 44))) < 0.9 or _line(x, y, ((20, 40), (25, 43), (23, 47))) < 0.9:
            v = 70
        for cx, cy, r in ((14, 43, 2.4), (27, 35, 2.0)):
            v = _barnacle(x, y, cx, cy, r, v)
        return v
    if y < 48 and x < 48:                                  # fists: knuckle grooves
        u, w = x - 32, y - 32
        v = 238 - _blot(x, y, 24) * 40
        if w >= 8 and u % 5 == 0:
            v = 60
        if 6 <= w <= 7:
            v = 85
        elif w == 8 and u % 5:
            v = 255
        return v
    if y < 48:
        return 255 - _n(x, y, 25) * 12                     # horns and glow
    if x < 32:                                             # the head plate, from above: bone
        u, w = x - 15.5, y - 55.5
        v = 255 - _blot(x, y, 26) * 28
        if abs(u) < 0.8 and w > 1:
            v = 200                                        # a short suture at the brow
        if math.hypot(u / 15.0, w / 7.5) > 0.86:
            v = 150                                        # rim
        if _line(x, y, ((7, 51), (10, 54), (9, 57))) < 0.8:
            v = 120
        return v
    u, w = x - 32, y - 48                                  # the face under the plate
    v = 225 - _blot(x, y, 27) * 40
    if w < 2:
        v = 90                                             # shadow of the brow
    for cx in (9.0, 22.0):
        if _oval(u, w, cx, 4.8, 5.0, 3.6) < 1.0:
            v = 28
    if 10 <= w <= 12 and 6 <= u <= 25:
        v = 45                                             # the mouth
        if u % 4 < 2 and w == 10:
            v = 240
    return v


SHEETS = {
    'husk_art': (64, 64, husk),
    'spit_art': (64, 64, spit),
    'brute_art': (64, 64, brute),
}
