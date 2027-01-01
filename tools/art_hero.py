"""Authored texture sheets for the Ashwarden.

Each sheet is greyscale and is multiplied by the model's vertex colours, so
white leaves a face as its vertex colour and darker texels shade it. A mesh
uses a sheet by naming it as its texture (Mesh('hero_art')) and giving explicit
UVs in texels. Sheets are stored with 16 grey levels and must be 16, 32 or 64
texels on each side.

The one sheet is 64x64 and holds five areas, each projected onto its parts by
build_player() (REGIONS is shared with it). The hero is seen mostly from behind
and above, about 40 pixels tall, so the shapes are big: folds and a hem on the
cape, plate edges on the shoulders, seams on the hood.
"""
import math

# name: (x, y, width, height) in texels. A part is mapped one texel inside.
REGIONS = {
    'cape': (0, 0, 32, 44),
    'pauldron': (32, 0, 32, 32),
    'hood': (32, 32, 32, 16),
    'plate': (0, 44, 32, 20),
    'weave': (32, 48, 32, 16),
}


def _grain(x, y, amp):
    return ((x * 7 + y * 13 + (x * y) % 5) % 5 - 2) * amp


def cape(u, v):
    """u across (0..1), v from the shoulders (0) to the hem (1)."""
    x = abs(u - 0.5) * 2.0                            # 0 at the spine, 1 at the edges
    # Three folds that open toward the hem: shadow troughs and lit ridges.
    fold = math.cos(x * math.pi * 2.6) * min(1.0, v * 1.6)
    g = 234 + 30 * fold
    if v < 0.10:                                      # the shadow under the shoulders
        g *= 0.66 + v * 3.4
    if x > 0.84:                                      # a dark welt down both edges
        g = 112
    # The hem: a black line, a bright trim with cut notches, a black edge.
    if 0.73 <= v < 0.80:
        g = 60
    elif 0.80 <= v < 0.95:
        g = 255 if int(u * 10 + (v - 0.80) * 9) % 2 == 0 else 170
    elif v >= 0.95:
        g = 120
    # A dark field behind the ember sign.
    d = math.hypot((u - 0.5) * 1.0, (v - 0.37) * 1.15)
    if d < 0.30:
        g = 112 if d < 0.25 else 170
    return g


def pauldron(u, v):
    """Seen from above: u across, v front to back, the crown at the middle."""
    r = math.hypot(u - 0.5, v - 0.5) * 2.0
    g = 255 - 40 * r
    if 0.46 <= r < 0.64:                              # the step between two lames
        g = 112
    elif 0.64 <= r < 0.76:
        g = 255
    if r > 0.90:
        g = 150
    for k in range(6):                                # rivets on the outer lame
        a = math.pi / 6 + k * math.pi / 3
        if math.hypot(u - 0.5 - 0.41 * math.sin(a), v - 0.5 - 0.41 * math.cos(a)) < 0.055:
            g = 80
    return g


def hood(u, v):
    """u round the head with the back of it at 0.5, v from the crown down."""
    g = 238 + _grain(int(u * 30), int(v * 14), 5)
    if abs(u - 0.5) < 0.045:                          # the ridge seam over the crown
        g = 96
    elif abs(u - 0.5) < 0.10:
        g = 255
    if abs(abs(u - 0.5) - 0.27) < 0.035 and v < 0.72:   # a fold either side of it
        g = 150
    if 0.70 <= v < 0.82:                              # stitched hem of the cowl
        g = 100
    elif 0.82 <= v:
        g = 255 if int(u * 14) % 2 else 185
    return g


def plate(u, v):
    """Steel: two overlapping lames, each with a lit lip, and rivets."""
    g = 232 - 30 * ((v * 2.0) % 1.0) + _grain(int(u * 30), int(v * 18), 5)
    f = (v * 2.0) % 1.0
    if f < 0.14:
        g = 255
    elif f > 0.80:
        g = 105
    if abs(u - 0.5) < 0.04:                           # keel
        g = 255
    elif 0.04 <= abs(u - 0.5) < 0.09:
        g = 150
    if 0.35 < f < 0.55 and (0.12 < u < 0.22 or 0.78 < u < 0.88):
        g = 85
    return g


def weave(u, v):
    """Cloth and leather: pleats with a stitched band along the bottom."""
    g = 232 + 22 * math.cos(u * math.pi * 10) + _grain(int(u * 30), int(v * 14), 6)
    if 0.74 <= v < 0.84:
        g = 110
    elif v >= 0.84:
        g = 255 if int(u * 15) % 2 else 200
    return g


def _sheet(x, y):
    for name, (x0, y0, w, h) in REGIONS.items():
        if x0 <= x < x0 + w and y0 <= y < y0 + h:
            u = min(1.0, max(0.0, (x + 0.5 - x0 - 1) / (w - 2)))
            v = min(1.0, max(0.0, (y + 0.5 - y0 - 1) / (h - 2)))
            return int(max(0, min(255, globals()[name](u, v))))
    return 255


SHEETS = {
    'hero_art': (64, 64, _sheet),
}
