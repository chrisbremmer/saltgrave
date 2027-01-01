"""Authored texture sheets for the Drowned Prior.

Each sheet is greyscale and is multiplied by the model's vertex colours, so
white leaves a face as its vertex colour and darker texels shade it. A mesh
uses a sheet by naming it as its texture (Mesh('prior_art')) and giving explicit
UVs in texels. Sheets are stored with 16 grey levels and must be 16, 32 or 64
texels on each side.

The whole Prior is painted from this one 64x64 sheet, so he costs one texture
upload. The areas are listed below; build_prior() maps its faces onto them.
"""
import math

# (u0, v0, u1, v1) in texels, one texel of margin already taken off.
FOLD = (1, 1, 30, 30)       # upper cloth: one fold, ridge at u0, trough at u1
SKIRT = (1, 33, 30, 62)     # lower robe: deeper fold, salt tide line, drowned hem
STOLE = (33, 1, 46, 62)     # the gold band: dark borders, embroidery, fringe
MITRE = (49, 1, 62, 30)     # the mitre's front plate: arched seams, drowned sun
FACE = (49, 33, 62, 46)     # what shows inside the hood
PLAIN = (49, 49, 62, 62)    # bone, hands, salt and wood: a quiet grain


def _grain(x, y):
    h = (x * 374761393 + y * 668265263) & 0xffffffff
    h = ((h ^ (h >> 13)) * 1274126177) & 0xffffffff
    return ((h >> 16) & 15) - 8


def _fold(u, deep):
    """u 0..1 from ridge to trough: a broad lit ridge, then a sharp dark crease."""
    if u < 0.35:
        return 255.0
    if u < 0.75:
        return 255.0 - (u - 0.35) / 0.4 * deep * 0.55
    return 255.0 - deep * 0.55 - (u - 0.75) / 0.25 * deep * 0.45


def _stole(u, v):
    """u 0..15 across, v 0..63 from the neck down."""
    if u < 3 or u > 12:                                  # dark selvedge, one bright thread inside it
        return 90
    if u in (3, 12):
        return 255
    if v >= 55:                                          # fringe
        return 255 if (u // 2) % 2 else 70
    if v >= 51:
        return 80
    k = (v + 4) % 18
    d = abs(u - 7.5) + abs(k - 6.5)
    if k in (0, 13):
        return 95                                        # stitched rails
    if k < 13 and 2.5 < d < 5.0:
        return 120                                       # a worked diamond
    return 235 + _grain(u, v)


def _mitre(u, v):
    """u 0..15 across, v 0..31 from the peak down to the brim."""
    if v >= 27:
        return 255 if v == 29 and u % 3 == 1 else 105    # the brim band
    if v == 26:
        return 150
    dx, dy = u - 7.5, v - 17.0
    r = math.hypot(dx, dy)
    if 3.6 < r < 5.2 and dy < 1.5:
        return 110                                       # the sun, half under
    if dy in (1.0, 2.0) or dy == 4.0:
        if abs(dx) < 5.5:
            return 120 if dy != 2.0 or int(u) % 3 else 220   # the water over it
    if abs(abs(dx) - (2.0 + v * 0.2)) < 0.6 and v < 11:
        return 160                                       # arched seams under the peak
    return 250 + _grain(u, v) // 2


def _face(u, v):
    dx = abs(u - 7.5)
    if 2.0 <= dx <= 5.5 and 4 <= v <= 8:
        return 30                                        # sockets, under the eyes
    if v in (11, 12) and dx < 4.5:
        return 255 if int(u) % 2 else 40                 # teeth
    if dx < 1.0 and 8 <= v <= 9:
        return 40
    return 140 - int(dx * 9)


def sheet(x, y):
    if x < 32:
        u = min(max((x - 1) / 29.0, 0.0), 1.0)
        if y < 32:
            g = _fold(u, 105) + _grain(x, y)
        else:
            v = y - 32
            g = _fold(u, 130) + _grain(x, y)
            if v in (20, 21):
                g = 255 if (x // 3) % 3 else 200         # salt tide line
            elif v >= 25:                                # waterlogged hem, dripping upward
                g = g * 0.34
            elif v >= 22 and (x % 7) < 25 - v:
                g = g * 0.45
    elif x < 48:
        g = _stole(x - 32, y)
    elif y < 32:
        g = _mitre(x - 48, y)
    elif y < 48:
        g = _face(x - 48, y - 32)
    else:
        g = 240 + _grain(x, y) * 2
    return int(max(0, min(255, g)))


SHEETS = {
    'prior_art': (64, 64, sheet),
}
