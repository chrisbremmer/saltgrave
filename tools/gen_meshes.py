#!/usr/bin/env python3
"""Builds every 3D model in Saltgrave from code and writes them as C arrays.

Usage: gen_meshes.py OUT_DIR   ->  OUT_DIR/meshes.c, OUT_DIR/meshes.h

Characters are rigs of rigid parts (torso, head, upper and lower limbs ...).
Each part is modelled around its joint, so the game animates a character by
rotating parts about their pivots; there are no skinned meshes or animation
files. Forms are lofted and smooth-shaded, coloured per vertex and given a
little material grain by a shared detail texture.
All art here is original to this project.
"""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from meshlib import Mesh, rgb, mix, scale_col, write_c  # noqa: E402
import art_hero  # noqa: E402

MESHES = []   # (NAME, Mesh)
RIGS = []     # (NAME, [(PART, MESH_NAME, parent PART or None, pivot)])


def reg(name, mesh):
    MESHES.append((name, mesh))
    return name


def rig(name, parts, height, floor_shade=0.6):
    """parts: [(PART, Mesh, parent, pivot)] -> registers meshes and the rig.

    Bakes a soft top-to-bottom gradient over the whole character (measured in
    the rest pose), which grounds it the way ambient occlusion would."""
    rows, origin = [], {}
    for part, mesh, parent, pivot in parts:
        base = origin[parent] if parent else (0.0, 0.0, 0.0)
        origin[part] = (base[0] + pivot[0], base[1] + pivot[1], base[2] + pivot[2])
        oy = origin[part][1]
        if not mesh.emissive:
            def grade(p, c, oy=oy):
                t = max(0.0, min(1.0, (oy + p[1]) / height))
                t = t * t * (3 - 2 * t)
                return scale_col(c, floor_shade + (1.0 - floor_shade) * t)
            mesh.tint(grade)
        mesh.ao = 1.0
        rows.append((part, reg('%s_%s' % (name, part), mesh), parent, pivot))
    RIGS.append((name, rows))


def front(base, face, back=None):
    """Loft colour: `face` down the front seam, `back` down the spine."""
    def fn(i):
        if i == 0:
            return face
        if back is not None and i == 4:
            return back
        return base
    return fn


def both(mesh, fn):
    """Run fn(side) for the left (-1) and right (+1) side."""
    for sx in (-1, 1):
        fn(sx)
    return mesh


# ---------------------------------------------------------------------------
# The Ashwarden: a hooded ember-knight. Crimson cloth over dark steel, a face
# lost in the hood but for two coals, and a blade that burns from within.
# ---------------------------------------------------------------------------
def _texel(region, u, v):
    """Texel coordinates of (u, v) in one area of the hero's sheet."""
    x0, y0, w, h = art_hero.REGIONS[region]
    return (x0 + 1 + min(1.0, max(0.0, u)) * (w - 2), y0 + 1 + min(1.0, max(0.0, v)) * (h - 2))


def _skin(mesh, region, project, wrap=False):
    """Lay one area of the hero's sheet over a mesh: project(point) -> (u, v).
    With `wrap`, u runs round the part and a face across the join is not
    stretched back over the whole area."""
    for f in mesh.faces:
        uv = [project(p) for p in f[0]]
        if wrap and max(u for u, _ in uv) - min(u for u, _ in uv) > 0.5:
            uv = [(u + 1.0 if u < 0.5 else u, v) for u, v in uv]
        f[3] = [_texel(region, u, v) for u, v in uv]
    return mesh


def build_player():
    cloth, cloth_dk, cloth_hi = rgb('a3261a'), rgb('4a0f0d'), rgb('d2452c')
    steel, steel_dk, steel_hi = rgb('8b93a2'), rgb('474d5a'), rgb('d3d9e2')
    leather, leather_dk, gold = rgb('4a3324'), rgb('2a1c15'), rgb('e0b04a')
    void, coal = rgb('0a0606'), rgb('ffe890')

    torso = Mesh('hero_art')
    torso.loft([((0, -0.03, 0), (0.200, 0.150), front(steel_dk, cloth)),
                ((0, 0.14, 0), (0.215, 0.160), front(steel, cloth_hi)),
                ((0, 0.30, 0.01), (0.275, 0.195), front(steel_hi, rgb('ffd27a'))),   # tabard mark
                ((0, 0.43, 0.0), (0.265, 0.180), front(steel, cloth_hi)),
                ((0, 0.50, 0.0), (0.130, 0.115), steel_dk)], n=8, sq=0.86)
    torso.loft([((0, 0.47, 0), (0.150, 0.130), gold),                          # gorget
                ((0, 0.56, 0), (0.120, 0.110), steel_dk)], n=8, cap1=False)
    _skin(torso, 'plate', lambda p: (0.5 + p[0] / 0.56, (0.52 - p[1]) / 0.55))
    for sx in (-1, 1):                                                         # pauldrons
        plates = Mesh('hero_art')
        plates.dome((sx * 0.350, 0.385, 0.0), (0.200, 0.165, 0.195), steel_hi, steel, n=6, steps=2)
        plates.dome((sx * 0.362, 0.375, 0.0), (0.222, 0.050, 0.216), gold, gold, n=6, steps=1)
        torso.add(_skin(plates, 'pauldron', lambda p: (0.5 + (p[0] - sx * 0.355) / 0.44, 0.5 + p[2] / 0.43)))

    hips = Mesh('hero_art')
    hips.loft([((0, -0.05, 0), (0.215, 0.165), leather_dk),                    # belt
               ((0, 0.05, 0), (0.220, 0.168), leather)], n=8, sq=0.86, cap1=False)
    hips.box((-0.055, -0.045, 0.150), (0.055, 0.045, 0.185), gold)             # buckle
    hips.loft([((0, -0.40, 0), (0.300, 0.250), front(cloth_dk, gold, cloth_dk)),   # skirts
               ((0, -0.34, 0), (0.290, 0.240), front(cloth_dk, cloth, cloth_dk)),
               ((0, -0.16, 0), (0.255, 0.205), front(cloth, rgb('f0a048'), cloth_dk)),
               ((0, -0.02, 0), (0.212, 0.162), front(cloth, cloth_hi, cloth))], n=8, cap1=False)
    hips.loft([((0, -0.02, 0), (0.160, 0.120), leather_dk),                    # pelvis under the skirts
               ((0, -0.20, 0), (0.150, 0.115), leather_dk)], n=6, cap0=True, cap1=False)
    _skin(hips, 'weave', lambda p: (0.5 + math.atan2(p[0], p[2]) / (2 * math.pi), (0.06 - p[1]) / 0.47), wrap=True)

    head = Mesh('hero_art')
    head.loft([((0, -0.04, -0.01), (0.215, 0.185), cloth_dk),                  # cowl over the shoulders
               ((0, 0.02, 0.0), (0.150, 0.140), cloth),
               ((0, 0.08, 0.0), (0.185, 0.185), front(cloth, void)),
               ((0, 0.19, 0.005), (0.215, 0.225), front(rgb('e8603a'), void)),
               ((0, 0.29, -0.010), (0.185, 0.205), front(cloth_hi, mix(void, cloth, 0.5))),
               ((0, 0.36, -0.045), (0.110, 0.130), cloth),
               ((0, 0.42, -0.110), (0.0, 0.0), cloth_dk)], n=8, cap1=False)
    # u runs round the hood with the back at the middle of the area; the seam is on the face.
    _skin(head, 'hood', lambda p: ((math.atan2(p[0], p[2] + 0.02) / (2 * math.pi)) % 1.0, (0.40 - p[1]) / 0.44), wrap=True)
    crest = Mesh('hero_art')                                                   # an iron fin over the crown
    ridge_pts = [(0.225, 0.150), (0.365, 0.075), (0.455, -0.060), (0.420, -0.175)]
    foot_pts = [(0.235, 0.080), (0.330, 0.000), (0.375, -0.070), (0.330, -0.135)]
    for k in range(3):
        a, b = (0, ridge_pts[k][0], ridge_pts[k][1]), (0, ridge_pts[k + 1][0], ridge_pts[k + 1][1])
        c, d = (0, foot_pts[k + 1][0], foot_pts[k + 1][1]), (0, foot_pts[k][0], foot_pts[k][1])
        crest.poly([a, b, c, d], gold)
        crest.poly([d, c, b, a], gold)
    head.add(_skin(crest, 'plate', lambda p: (0.35, 0.05)))

    visor = Mesh(emissive=True)                                                # coals that burn in the hood
    for sx in (-1, 1):                                                         # slanted slits laid on the cowl
        slit = [(sx * 0.016, 0.122, 0.224), (sx * 0.134, 0.146, 0.186),
                (sx * 0.134, 0.214, 0.208), (sx * 0.016, 0.180, 0.246)]
        visor.poly(slit if sx > 0 else slit[::-1], coal)

    def arm():
        m = Mesh('hero_art')
        m.limb(0.28, 0.092, 0.075, cloth, cloth_dk, n=6)
        return _skin(m, 'weave', lambda p: (0.5 + p[0] / 0.24, -p[1] / 0.42))

    def forearm():
        m = Mesh('hero_art')
        m.limb(0.25, 0.072, 0.086, steel_dk, steel, n=6)
        m.loft([((0, -0.08, 0), (0.094, 0.094), steel_hi),                     # vambrace cuff
                ((0, -0.03, 0), (0.084, 0.084), gold)], n=6, cap1=False)
        m.ellipsoid((0, -0.315, 0.005), (0.068, 0.075, 0.078), leather, leather_dk, n=6, m=3)
        return _skin(m, 'plate', lambda p: (0.5 + p[0] / 0.24, -p[1] / 0.40))

    sword = Mesh('hero_art')
    sword.loft([((0, -0.13, 0), (0.024, 0.024), leather_dk),
                ((0, 0.10, 0), (0.024, 0.024), leather)], n=5, cap0=True)
    sword.octa((0, -0.165, 0), (0.045, 0.05, 0.045), gold)
    sword.box((-0.17, 0.095, -0.035), (0.17, 0.145, 0.035), gold)
    for sx in (-1, 1):
        sword.spike((sx * 0.17, 0.12, 0), 0.10, 0.035, gold, rz=-sx * 70, n=4)

    _skin(sword, 'plate', lambda p: (0.5 + p[0] / 0.6, (0.16 - p[1]) / 0.40))

    blade = Mesh(emissive=True, crease=30)
    edge, ridge, root, tip = rgb('ff5a10'), rgb('ffe9a0'), rgb('b02c08'), rgb('fff8dc')

    def blade_col(lo, hi):
        return lambda i: hi if i % 2 == 0 else lo
    blade.loft([((0, 0.0, 0), (0.085, 0.026), blade_col(root, edge)),
                ((0, 0.14, 0), (0.098, 0.028), blade_col(edge, ridge)),
                ((0, 0.92, 0), (0.074, 0.022), blade_col(edge, ridge)),
                ((0, 1.20, 0), (0.0, 0.0), tip)], n=4, phase=math.pi / 2, cap0=True, cap1=False, smooth=False)

    def thigh():
        m = Mesh('hero_art')
        m.limb(0.36, 0.108, 0.088, leather, leather_dk, n=6)
        return _skin(m, 'weave', lambda p: (0.5 + p[0] / 0.25, -p[1] / 0.50))

    def shin():
        m = Mesh('hero_art')
        m.limb(0.36, 0.090, 0.072, steel, steel_dk, n=6)
        m.dome((0, -0.04, 0.045), (0.070, 0.085, 0.060), steel_hi, steel, n=5, steps=2)       # knee cop
        m.ellipsoid((0, -0.415, 0.055), (0.082, 0.062, 0.155), leather, leather_dk, n=6, m=3)  # boot
        return _skin(m, 'plate', lambda p: (0.5 + p[0] / 0.22, -p[1] / 0.50))

    cape = Mesh('hero_art', crease=80, ao=0.98)
    cols, rows, length = 4, 5, 1.02
    def cape_pt(i, j):
        u, t = i / cols, j / rows
        w = 0.46 + 0.30 * t
        y = -t * length - (0.07 if (j == rows and i % 2 == 1) else 0.0)
        z = -0.02 - 0.20 * t * (1.0 - 0.55 * (2 * u - 1) ** 2) - 0.05 * math.sin(t * math.pi)
        return ((u - 0.5) * w, y, z)
    for j in range(rows):
        for i in range(cols):
            a, b, c, d = cape_pt(i, j), cape_pt(i + 1, j), cape_pt(i + 1, j + 1), cape_pt(i, j + 1)
            t0, t1 = j / rows, (j + 1) / rows
            ember = rgb('ffa030')
            def outer(t):
                c = mix(rgb('ff5a34'), rgb('e03c26'), min(1.0, t * 1.25))
                return mix(c, ember, min(1.0, max(0.0, (t - 0.6) / 0.2)))            # ember trim at the hem
            o0, o1 = outer(t0), outer(t1)
            n0, n1 = scale_col(o0, 0.62), scale_col(o1, 0.62)
            ua, ub = i / cols, (i + 1) / cols
            uvs = [_texel('cape', ua, t0), _texel('cape', ub, t0), _texel('cape', ub, t1), _texel('cape', ua, t1)]
            cape.poly([b, a, d, c], o0, cols=[o0, o0, o1, o1], uvs=[uvs[1], uvs[0], uvs[3], uvs[2]])  # outer face (-Z)
            cape.poly([a, b, c, d], n0, cols=[n0, n0, n1, n1], uvs=uvs)        # lining
    # The Warden's sign on the back: an ember flame, laid just proud of the cloth.
    def mark(u, t):
        x, y, z = cape_pt(u * cols, t * rows)
        return (x, y, z - 0.035)
    flame = [(0.50, 0.17), (0.66, 0.38), (0.62, 0.49), (0.50, 0.56), (0.38, 0.49), (0.34, 0.38)]
    heart = mark(0.50, 0.43)
    white = _texel('plate', 0.5, 0.03)
    for k in range(6):
        a, b = mark(*flame[k]), mark(*flame[(k + 1) % 6])
        cape.poly([a, b, heart], rgb('ffb038'), cols=[rgb('ffa030'), rgb('ffa030'), rgb('fff0b0')],
                  uvs=[white, white, white])

    rig('PL', [
        ('HIPS', hips, None, (0, 0.92, 0)),
        ('TORSO', torso, None, (0, 0.95, 0)),
        ('HEAD', head, 'TORSO', (0, 0.53, 0.0)),
        ('VISOR', visor, 'HEAD', (0, 0, 0)),
        ('ARM_L', arm(), 'TORSO', (-0.335, 0.40, 0)),
        ('FOREARM_L', forearm(), 'ARM_L', (0, -0.28, 0)),
        ('ARM_R', arm(), 'TORSO', (0.335, 0.40, 0)),
        ('FOREARM_R', forearm(), 'ARM_R', (0, -0.28, 0)),
        ('SWORD', sword, 'FOREARM_R', (0, -0.315, 0.02)),
        ('BLADE', blade, 'SWORD', (0, 0.145, 0)),
        ('LEG_L', thigh(), None, (-0.115, 0.86, 0)),
        ('SHIN_L', shin(), 'LEG_L', (0, -0.36, 0)),
        ('LEG_R', thigh(), None, (0.115, 0.86, 0)),
        ('SHIN_R', shin(), 'LEG_R', (0, -0.36, 0)),
        ('CAPE', cape, 'TORSO', (0, 0.46, -0.165)),
    ], height=1.9)


# ---------------------------------------------------------------------------
# The three lesser enemies are each painted from one authored sheet
# (tools/art_foes.py). skin() lays a mesh's faces flat onto a region of it.
#   husk_art   face 0,0 32x32; chest 32,0 32x32; back 0,32 32x16;
#              rags 32,32 32x16; skin 0,48 32x16; plain 32,48 32x16
#   spit_art   shell 0,0 48x48; plain 48,0 16x16; legs 48,16 16x32;
#              belly 0,48 48x16; lips 48,48 16x16
#   brute_art  back 0,0 32x32; chest 32,0 32x32; limb 0,32 32x16;
#              fist 32,32 16x16; plain 48,32 16x16; head plate 0,48 32x16;
#              face 32,48 32x16
# ---------------------------------------------------------------------------
def skin(mesh, rect, axes='xy', where=None, box=None):
    """Give the faces picked by where(normal) UVs that stretch their extent
    (or `box` = (u0, u1, v0, v1) in metres) over `rect` = (x, y, w, h) texels.
    An axis of y runs down the sheet from the top of the model."""
    picked = []
    for f in mesh.faces:
        pts = f[0]
        n = [0.0, 0.0, 0.0]
        for i in range(len(pts)):                       # Newell: safe for slivers
            a, b = pts[i], pts[(i + 1) % len(pts)]
            n[0] += (a[1] - b[1]) * (a[2] + b[2])
            n[1] += (a[2] - b[2]) * (a[0] + b[0])
            n[2] += (a[0] - b[0]) * (a[1] + b[1])
        l = sum(c * c for c in n) ** 0.5 or 1.0
        if where is None or where([c / l for c in n]):
            picked.append(f)
    if not picked:
        return mesh
    ia, ib = 'xyz'.index(axes[0]), 'xyz'.index(axes[1])
    if box is None:
        us = [p[ia] for f in picked for p in f[0]]
        vs = [p[ib] for f in picked for p in f[0]]
        box = (min(us), max(us), min(vs), max(vs))
    u0, u1, v0, v1 = box
    x, y, w, h = rect
    for f in picked:
        uv = []
        for p in f[0]:
            s = min(1.0, max(0.0, (p[ia] - u0) / max(u1 - u0, 1e-6)))
            t = min(1.0, max(0.0, (p[ib] - v0) / max(v1 - v0, 1e-6)))
            if axes[1] == 'y':
                t = 1.0 - t
            uv.append((x + 0.5 + s * (w - 1), y + 0.5 + t * (h - 1)))
        f[3] = uv
    return mesh


# ---------------------------------------------------------------------------
# Brine Husk: a drowned pilgrim, bloated and salt-bleached, that lurches up
# out of the flooded floor. Pale cold flesh so it reads against warm stone,
# over sodden green rags that stand off the black water.
# ---------------------------------------------------------------------------
def build_husk():
    flesh, flesh_dk, flesh_hi = rgb('b4d0b2'), rgb('6e9280'), rgb('e0f2d8')
    rust = rgb('5aa888')                                                  # verdigris
    rag, rag_dk = rgb('769458'), rgb('526e42')
    bone, kelp, glow = rgb('f0ecd6'), rgb('3c6438'), rgb('c8fff0')
    void = rgb('0b1210')
    face, chest, back = (0, 0, 32, 32), (32, 0, 32, 32), (0, 32, 32, 16)
    rags, hide, plain = (32, 32, 32, 16), (0, 48, 32, 16), (32, 48, 32, 16)

    body = Mesh('husk_art')
    torso = Mesh('husk_art')
    torso.loft([((0, -0.10, 0.0), (0.170, 0.130), flesh_dk),
                ((0, 0.10, 0.01), (0.150, 0.120), front(flesh, flesh_dk)),
                ((0, 0.32, 0.05), (0.215, 0.165), front(flesh, flesh_hi)),
                ((0, 0.46, 0.10), (0.200, 0.150), flesh_hi),
                ((0, 0.54, 0.13), (0.075, 0.075), flesh)], n=6, cap0=True)
    box = (-0.19, 0.19, -0.04, 0.54)
    skin(torso, chest, box=box)
    skin(torso, back, where=lambda n: n[2] < -0.15, box=box)
    body.add(torso)
    wrap = Mesh('husk_art')
    wrap.loft([((0, -0.34, 0.0), (0.225, 0.185), rag_dk),                     # ragged wrap
               ((0, -0.03, 0.0), (0.185, 0.145), rag)], n=6, cap1=False)
    body.add(skin(wrap, rags))
    trim = Mesh('husk_art')
    trim.loft([((0, 0.47, 0.115), (0.105, 0.105), rust),                       # iron collar, gone green
               ((0, 0.53, 0.130), (0.100, 0.100), scale_col(rust, 0.6))], n=6, cap1=False)
    trim.dome((-0.17, 0.40, 0.02), (0.090, 0.085, 0.090), bone, flesh_dk, n=5, steps=2)   # barnacles
    trim.dome((0.10, 0.36, -0.09), (0.075, 0.075, 0.075), bone, flesh_dk, n=5, steps=2)
    body.add(skin(trim, plain))
    weed = Mesh('husk_art')
    for dx in (-0.07, 0.0, 0.08):                                              # kelp down the back
        weed.quad((dx - 0.035, 0.44, -0.07), (dx + 0.035, 0.44, -0.07),
                  (dx + 0.02, -0.05, -0.19), (dx - 0.02, -0.05, -0.19), kelp)
    body.add(skin(weed, rags))

    head = Mesh('husk_art')
    head.ellipsoid((0, 0.125, 0.02), (0.140, 0.160, 0.160), flesh_hi, flesh, n=6, m=4)
    skin(head, hide)
    skin(head, face, where=lambda n: n[2] > 0.15, box=(-0.125, 0.125, -0.03, 0.27))
    jaw = Mesh('husk_art')
    jaw.ellipsoid((0, -0.025, 0.075), (0.085, 0.055, 0.085), void, flesh_dk, n=5, m=2)    # slack jaw
    head.add(skin(jaw, hide))
    eyes = Mesh('husk_art')
    for sx in (-1, 1):                                                         # pinpricks in the sockets
        eyes.quad((sx * 0.052 - 0.020, 0.108, 0.168), (sx * 0.052 + 0.020, 0.108, 0.168),
                  (sx * 0.052 + 0.020, 0.140, 0.165), (sx * 0.052 - 0.020, 0.140, 0.165), glow)
    head.add(skin(eyes, plain))

    def arm(sx):
        m = Mesh('husk_art')
        m.limb(0.30, 0.070, 0.054, flesh, flesh_dk, n=4, phase=math.pi / 4)
        return skin(m, hide)

    def forearm(sx):                                    # its own joint: drawn back, then thrown
        m = Mesh('husk_art')
        m.limb(0.30, 0.054, 0.052, flesh_dk, flesh_hi, n=4, phase=math.pi / 4)
        skin(m, hide)
        claws = Mesh('husk_art')
        for k in (-1, 0, 1):
            claws.spike((k * 0.034, -0.32, 0.0), 0.13, 0.022, bone, rx=180 + k * 4, rz=k * 18, n=3)
        return m.add(skin(claws, plain))

    def thigh():
        m = Mesh('husk_art')
        m.limb(0.36, 0.090, 0.072, rag, flesh_dk, n=4, phase=math.pi / 4)     # skin shows at the knee
        return skin(m, rags)

    def shin():
        m = Mesh('husk_art')
        m.limb(0.36, 0.062, 0.050, flesh_dk, flesh, n=4, phase=math.pi / 4)
        m.ellipsoid((0, -0.395, 0.05), (0.062, 0.045, 0.125), flesh, flesh_dk, n=5, m=2)
        return skin(m, hide)

    rig('HUSK', [
        ('BODY', body, None, (0, 0.82, 0)),
        ('HEAD', head, 'BODY', (0, 0.55, 0.14)),
        ('ARM_L', arm(-1), 'BODY', (-0.225, 0.43, 0.09)),
        ('ARM_R', arm(1), 'BODY', (0.225, 0.43, 0.09)),
        ('LEG_L', thigh(), None, (-0.10, 0.80, 0)),
        ('SHIN_L', shin(), 'LEG_L', (0, -0.36, 0)),
        ('LEG_R', thigh(), None, (0.10, 0.80, 0)),
        ('SHIN_R', shin(), 'LEG_R', (0, -0.36, 0)),
        ('FOREARM_L', forearm(-1), 'ARM_L', (0, -0.30, 0)),
        ('FOREARM_R', forearm(1), 'ARM_R', (0, -0.30, 0)),
    ], height=1.6)


# ---------------------------------------------------------------------------
# Salt Spitter: a tide-pool horror under a ridged violet shell. Its throat
# sac swells and glows before it spits, which is the player's cue to move.
# ---------------------------------------------------------------------------
def build_spitter():
    shell, shell_dk, shell_hi = rgb('8456ac'), rgb('34204e'), rgb('c49ae4')
    belly, spine = rgb('d9c9a8'), rgb('f2ead2')
    mouth, eye, pupil = rgb('2a0a18'), rgb('ffe65a'), rgb('201008')
    sac_lo, sac_hi = rgb('58d818'), rgb('eaff9a')
    under, under_mid = rgb('6a4a6c'), rgb('a8849c')     # on its back it must not look like a dish
    top, plain = (0, 0, 48, 48), (48, 0, 16, 16)
    legs, plates_, lips = (48, 16, 16, 32), (0, 48, 48, 16), (48, 48, 16, 16)

    def plates(lo, hi):
        return lambda i: hi if i % 2 == 0 else lo

    body = Mesh('spit_art')
    carapace = Mesh('spit_art')
    carapace.loft([((0, -0.24, 0.02), (0.0, 0.0), under),
                   ((0, -0.20, 0.02), (0.30, 0.36), under_mid),
                   ((0, -0.06, 0.0), (0.44, 0.50), plates(shell_dk, shell)),
                   ((0, 0.10, -0.02), (0.42, 0.49), plates(shell, shell_hi)),
                   ((0, 0.24, -0.05), (0.28, 0.36), plates(shell, shell_hi)),
                   ((0, 0.31, -0.08), (0.0, 0.0), shell_hi)], n=10, cap1=False, uwrap=3)
    whole = (-0.47, 0.47, -0.55, 0.45)
    skin(carapace, top, axes='xz', box=whole)
    skin(carapace, plates_, axes='xz', where=lambda n: n[1] < -0.3, box=whole)
    body.add(carapace)
    crest = Mesh('spit_art')
    for z, h in ((0.16, 0.20), (-0.06, 0.26), (-0.28, 0.20), (-0.44, 0.13)):   # dorsal spines
        y = 0.30 - 0.5 * (z + 0.08) ** 2
        crest.spike((0, y - 0.03, z), h, 0.065, shell_dk, spine, rx=-22, n=4)
    for sx in (-1, 1):
        crest.spike((sx * 0.30, 0.16, -0.20), 0.18, 0.055, shell_dk, spine, rz=-sx * 40, rx=-20, n=4)
        crest.loft([((sx * 0.16, 0.16, 0.30), (0.040, 0.040), shell_dk),       # eye stalks
                    ((sx * 0.21, 0.36, 0.36), (0.032, 0.032), shell)], n=4, cap1=False)
        crest.ellipsoid((sx * 0.21, 0.41, 0.36), (0.090, 0.090, 0.090), eye, rgb('c88a10'), n=6, m=3)
        crest.box((sx * 0.21 - 0.03, 0.385, 0.435), (sx * 0.21 + 0.03, 0.435, 0.457), pupil, skip='z')
    body.add(skin(crest, plain))

    def leg(sx, sz):
        m = Mesh('spit_art')
        m.limb(0.24, 0.080, 0.060, shell, shell_dk, n=4)
        lower = Mesh('spit_art')
        lower.limb(0.30, 0.060, 0.022, shell_dk, spine, n=4)
        skin(m, legs, box=(-0.08, 0.08, -0.54, 0.05))
        skin(lower, legs, box=(-0.08, 0.08, -0.30, 0.29))
        m.add(lower.rot_z(sx * 70).move(0, -0.24, 0))
        return m.rot_z(-sx * 78).rot_y(sz * sx * 28)

    snout = Mesh('spit_art')
    s = Mesh('spit_art')
    s.loft([((0, 0.0, 0), (0.200, 0.150), shell),
            ((0, 0.13, 0), (0.150, 0.115), shell_dk),
            ((0, 0.22, 0), (0.190, 0.150), belly),
            ((0, 0.19, 0), (0.125, 0.095), mouth)], n=8, cap1=True)
    snout.add(s.rot_x(90))
    for sx in (-1, 1):                                                         # mandibles
        snout.spike((sx * 0.15, -0.05, 0.16), 0.20, 0.04, spine, rx=78, rz=sx * 14, n=3)
    skin(snout, lips)

    sac = Mesh(emissive=True)                           # veined, so that it reads as swelling
    vein = lambda c, d: (lambda i: c if i % 2 == 0 else d)
    sac.loft([((0, -0.15, 0), (0.0, 0.0), sac_lo),
              ((0, -0.08, 0), (0.15, 0.15), vein(sac_lo, rgb('2c7010'))),
              ((0, 0.07, 0), (0.15, 0.15), vein(sac_hi, rgb('74c828'))),
              ((0, 0.15, 0), (0.0, 0.0), sac_hi)], n=6, cap1=False)

    # The wound it dies of: a black split down the shell, kept small inside the
    # body while it lives (spitter_pose) and opened by death_pose.
    split = Mesh('spit_art')
    dark, lip = rgb('14061e'), rgb('94708c')
    ridge = [(0.02, 0.150, 0.27), (-0.05, 0.285, 0.10), (0.05, 0.345, -0.08), (-0.04, 0.300, -0.24),
             (0.03, 0.190, -0.40)]
    wide = (0.0, 0.105, 0.075, 0.115, 0.0)
    for k in range(4):
        (ax, ay, az), (bx, by, bz) = ridge[k], ridge[k + 1]
        wa, wb = wide[k], wide[k + 1]
        for sx in (-1, 1):
            quad = [(ax, ay + 0.012, az), (bx, by + 0.012, bz),
                    (bx + sx * wb, by - 0.004, bz), (ax + sx * wa, ay - 0.004, az)]
            quad = [q for i, q in enumerate(quad) if q != quad[i - 1]]
            if sx > 0:
                quad.reverse()
            split.poly(quad, dark, cols=[dark if abs(q[0] - (ax if q[2] == az else bx)) < 1e-6 else lip
                                         for q in quad])
    skin(split, plain)

    rig('SPIT', [
        ('BODY', body, None, (0, 0.50, 0)),
        ('SNOUT', snout, 'BODY', (0, -0.02, 0.42)),
        ('SAC', sac, 'BODY', (0, -0.19, 0.34)),
        ('LEG_FL', leg(-1, 1), 'BODY', (-0.33, -0.12, 0.24)),
        ('LEG_FR', leg(1, 1), 'BODY', (0.33, -0.12, 0.24)),
        ('LEG_BL', leg(-1, -1), 'BODY', (-0.35, -0.12, -0.22)),
        ('LEG_BR', leg(1, -1), 'BODY', (0.35, -0.12, -0.22)),
        ('SPLIT', split, 'BODY', (0, 0.012, 0)),
    ], height=1.0, floor_shade=0.7)


# ---------------------------------------------------------------------------
# Tidebound Brute: a drowned giant armoured in shell. Three colour areas, so it
# reads from any side at forty pixels: a teal back over a narrow waist, forearms
# and fists a step darker, and a head under a broad plate of bare bone.
# ---------------------------------------------------------------------------
def build_brute():
    hide, hide_dk, hide_hi = rgb('6cb4a2'), rgb('38625e'), rgb('94d8be')
    deep, deep_hi = rgb('2e6a60'), rgb('428478')                             # forearms, fists, feet
    belly, coral, coral_hi = rgb('1c3038'), rgb('84c4b0'), rgb('d8f4e8')     # cold sea-growths
    bone, bone_dk, glow = rgb('e6d8ac'), rgb('9c9070'), rgb('8afff4')
    iron = rgb('343c48')
    backs, chest, limbs = (0, 0, 32, 32), (32, 0, 32, 32), (0, 32, 32, 16)
    fists, plain = (32, 32, 16, 16), (48, 32, 16, 16)
    helm, visage = (0, 48, 32, 16), (32, 48, 32, 16)

    torso = Mesh('brute_art')
    trunk = Mesh('brute_art')
    trunk.loft([((0, -0.28, 0.0), (0.330, 0.260), hide_dk),
                ((0, -0.04, 0.02), (0.310, 0.260), front(hide_dk, belly, hide_dk)),      # the waist
                ((0, 0.32, 0.03), (0.560, 0.410), front(hide, belly, hide)),
                ((0, 0.58, 0.04), (0.580, 0.390), front(hide_hi, hide_hi, hide_hi)),
                ((0, 0.72, 0.08), (0.230, 0.190), hide_dk)], n=8, cap0=True)
    box = (-0.58, 0.58, -0.10, 0.74)
    skin(trunk, backs, box=box)
    skin(trunk, chest, where=lambda n: n[2] > 0.3, box=box)
    torso.add(trunk)
    girdle = Mesh('brute_art')
    girdle.loft([((0, -0.30, 0.0), (0.365, 0.295), iron),                      # rusted girdle
                 ((0, -0.15, 0.01), (0.350, 0.290), scale_col(iron, 1.6))], n=8, cap1=False)
    torso.add(skin(girdle, limbs))
    growth = Mesh('brute_art')
    for sx in (-1, 1):
        growth.dome((sx * 0.50, 0.52, 0.0), (0.27, 0.22, 0.28), coral, hide_dk, n=6, steps=2)
    torso.add(skin(growth, backs, axes='xz'))
    barbs = Mesh('brute_art')
    for sx in (-1, 1):
        barbs.spike((sx * 0.58, 0.64, -0.02), 0.34, 0.085, coral, coral_hi, rz=-sx * 40, n=4)
        barbs.spike((sx * 0.40, 0.68, -0.20), 0.24, 0.070, hide, coral_hi, rz=-sx * 16, rx=-34, n=4)
    for z, y, h in ((-0.32, 0.44, 0.22), (-0.32, 0.18, 0.17)):                  # spine ridge
        barbs.spike((0, y, z), h, 0.08, hide_dk, coral, rx=-66, n=4)
    torso.add(skin(barbs, plain))

    head = Mesh('brute_art')
    skull = Mesh('brute_art')
    skull.ellipsoid((0, 0.08, 0.02), (0.190, 0.185, 0.205), bone_dk, deep, n=6, m=4)
    skin(skull, limbs)
    skin(skull, visage, where=lambda n: n[2] > 0.25, box=(-0.18, 0.18, -0.08, 0.22))
    head.add(skull)
    plate = Mesh('brute_art')                           # the broad bone shield: the brightest thing on him
    plate.loft([((0, 0.150, 0.03), (0.300, 0.265), bone_dk),
                ((0, 0.215, 0.00), (0.255, 0.225), bone),
                ((0, 0.265, -0.03), (0.130, 0.120), rgb('fff4cc'))], n=8, smooth=False)
    head.add(skin(plate, helm, axes='xz'))
    trim = Mesh('brute_art')
    for sx in (-1, 1):
        trim.spike((sx * 0.100, -0.01, 0.185), 0.17, 0.042, bone, rx=8, rz=-sx * 8, n=3)    # tusks
        trim.spike((sx * 0.22, 0.19, -0.03), 0.30, 0.075, bone, rz=-sx * 70, rx=-10, n=4)  # horns
        trim.quad((sx * 0.082 - 0.032, 0.092, 0.230), (sx * 0.082 + 0.032, 0.092, 0.230),
                  (sx * 0.082 + 0.032, 0.132, 0.228), (sx * 0.082 - 0.032, 0.132, 0.228), glow)
    head.add(skin(trim, plain))

    def inner(m, sx):                                                          # dark inside, so the arm parts from the chest
        return m.tint(lambda p, c: belly if p[0] * sx < -0.06 else c)

    def arm(sx):
        m = Mesh('brute_art')
        m.limb(0.42, 0.170, 0.135, hide, hide_dk, n=6, bulge=1.12)
        return skin(inner(m, sx), limbs)

    def forearm(sx):
        m = Mesh('brute_art')
        m.limb(0.42, 0.135, 0.190, deep, deep_hi, n=6, bulge=1.05)
        inner(m, sx)
        skin(m, limbs)
        fist = Mesh('brute_art')
        fist.ellipsoid((0, -0.53, 0.02), (0.235, 0.205, 0.240), deep_hi, deep, n=6, m=3)
        m.add(skin(fist, fists))
        studs = Mesh('brute_art')
        for k in (-1, 0, 1):                                                   # pale knuckles
            studs.spike((k * 0.11, -0.62, 0.18), 0.14, 0.055, coral, coral_hi, rx=118, rz=k * 12, n=3)
        studs.dome((sx * 0.12, -0.26, 0.0), (0.09, 0.09, 0.11), coral, hide_dk, n=5, steps=1)
        return m.add(skin(studs, plain))

    def leg():
        m = Mesh('brute_art')
        m.limb(0.34, 0.180, 0.150, hide_dk, hide_dk, n=6)
        lower = Mesh('brute_art')
        lower.limb(0.30, 0.150, 0.135, deep, deep, n=6)
        lower.ellipsoid((0, -0.335, 0.07), (0.175, 0.095, 0.235), deep_hi, deep, n=6, m=2)
        m.add(lower.move(0, -0.34, 0))
        return skin(m, limbs)

    rig('BRUTE', [
        ('TORSO', torso, None, (0, 1.02, 0)),
        ('HEAD', head, 'TORSO', (0, 0.66, 0.31)),
        ('ARM_L', arm(-1), 'TORSO', (-0.62, 0.50, 0.04)),
        ('FOREARM_L', forearm(-1), 'ARM_L', (0, -0.42, 0)),
        ('ARM_R', arm(1), 'TORSO', (0.62, 0.50, 0.04)),
        ('FOREARM_R', forearm(1), 'ARM_R', (0, -0.42, 0)),
        ('LEG_L', leg(), None, (-0.25, 0.80, 0)),
        ('LEG_R', leg(), None, (0.25, 0.80, 0)),
    ], height=2.1)


# ---------------------------------------------------------------------------
# The Drowned Prior: the abbot who rang the bell as the sea came in. He hangs
# above the floor in salt-stiff vestments, mitred, with a trident crozier.
# ---------------------------------------------------------------------------
def build_prior():
    import art_prior as art
    lower_c, lower_dk = rgb('34a494'), rgb('22776d')                          # lighter skirt under a dark body
    upper, upper_dk = rgb('124a4e'), rgb('0a2e32')
    hem = rgb('103234')
    pall, pall_dk = rgb('443270'), rgb('241a44')                              # violet mantle, wider than anything under it
    gilt = rgb('e8b440')                                                      # the one accent
    salt = rgb('b8d8c4')
    bone, bone_dk, glow = rgb('dcd8c4'), rgb('8a8c7a'), rgb('c8fff0')
    void, wood, verd = rgb('08060c'), rgb('4a5c50'), rgb('78c4a0')
    waist = 0.80                                                              # ROBE turns here, and the skirt hangs from it

    def atlas(m, reg, y0, y1):
        """Map a lofted mesh onto one area of the sheet: facets alternate
        ridge to trough across it, height runs down it."""
        u0, v0, u1, v1 = reg
        for f in m.faces:
            uvs = []
            for i, p in enumerate(f[0]):
                if f[3]:
                    k = f[3][i][0]
                    a = 1.0 - abs((k % 2.0) - 1.0)
                else:
                    a = 0.25
                t = min(max((y1 - p[1]) / (y1 - y0), 0.0), 1.0)
                uvs.append((u0 + (u1 - u0) * a, v0 + (v1 - v0) * t))
            f[3] = uvs
        return m

    def part():
        return Mesh('prior_art')

    def loft(reg, rings, n, y0=None, y1=None, **kw):
        m = part().loft(rings, n=n, uwrap=n, tw=1.0, **kw)
        ys = [r[0][1] for r in rings]
        return atlas(m, reg, min(ys) if y0 is None else y0, max(ys) if y1 is None else y1)

    def flat(m, pts, col, reg, st, cols=None):
        """One polygon with its corners placed on an area by (s, t) in 0..1."""
        u0, v0, u1, v1 = reg
        m.poly(pts, col, cols=cols, uvs=[(u0 + (u1 - u0) * s, v0 + (v1 - v0) * t) for s, t in st])

    def stole(m, path):
        """A raised band down the front. path: (y, z, half width, sag of the
        edges behind the middle, t along the embroidery, colour)."""
        for (y0, z0, w0, d0, t0, c0), (y1, z1, w1, d1, t1, c1) in zip(path, path[1:]):
            for side, s0, s1 in ((-1, 0.0, 0.5), (1, 0.5, 1.0)):
                a = (side * w1, y1, z1 - d1) if side < 0 else (0.0, y1, z1)
                b = (0.0, y1, z1) if side < 0 else (side * w1, y1, z1 - d1)
                c = (0.0, y0, z0) if side < 0 else (side * w0, y0, z0 - d0)
                d = (side * w0, y0, z0 - d0) if side < 0 else (0.0, y0, z0)
                # bottom-left, bottom-right, top-right, top-left
                flat(m, [a, b, c, d], c0, art.STOLE, [(s0, t1), (s1, t1), (s1, t0), (s0, t0)],
                     cols=[c1, c1, c0, c0])

    # The skirt: hem to waist, hung under ROBE so it can trail when he kneels.
    skirt = loft(art.SKIRT, [((0, 0.09, 0), (0.50, 0.47), hem),
                             ((0, 0.24, 0), (0.455, 0.425), lower_dk),
                             ((0, 0.50, 0), (0.315, 0.290), lower_c),
                             ((0, 0.86, 0), (0.225, 0.195), lower_c)], 10, cap0=False, cap1=True)
    skirt._map(lambda p: (p[0], p[1] + (0.10 if p[1] < 0.15 and
                                        math.sin(5 * math.atan2(p[0], p[2])) > 0.2 else 0.0), p[2]))
    under = part()                                                             # darkness, seen when it swings back
    under.loft([((0, 0.20, 0), (0.0, 0.0), void), ((0, 0.19, 0), (0.46, 0.43), void)], n=8, cap1=False)
    skirt.add(atlas(under, art.PLAIN, 0.0, 1.0))
    stole(skirt, [(0.86, 0.222, 0.115, 0.034, 0.45, gilt), (0.50, 0.318, 0.130, 0.040, 0.72, gilt),
                  (0.20, 0.468, 0.160, 0.052, 1.0, gilt)])
    skirt.move(0, -waist, 0)

    robe = loft(art.FOLD, [((0, 0.66, 0), (0.0, 0.0), upper_dk),
                           ((0, 0.76, 0), (0.238, 0.210), upper_dk),           # sash
                           ((0, 0.90, 0), (0.228, 0.196), upper_dk),
                           ((0, 0.92, 0), (0.225, 0.190), upper),
                           ((0, 1.40, 0), (0.310, 0.215), upper)], 8, cap0=False, cap1=True)
    stole(robe, [(1.40, 0.232, 0.130, 0.036, 0.18, gilt), (0.86, 0.222, 0.115, 0.034, 0.45, gilt)])
    robe.move(0, -waist, 0)

    torso = loft(art.FOLD, [((0, -0.06, 0.0), (0.290, 0.205), upper),
                            ((0, 0.22, 0.01), (0.370, 0.245), upper),
                            ((0, 0.46, 0.01), (0.360, 0.225), pall_dk),
                            ((0, 0.58, 0.01), (0.130, 0.115), pall_dk)], 8, cap1=True)
    torso.add(loft(art.FOLD, [((0, 0.24, 0.0), (0.640, 0.300), lower_c),        # mantle, teal hemmed: the widest thing he has
                              ((0, 0.305, 0.0), (0.640, 0.305), lower_dk),
                              ((0, 0.315, 0.0), (0.636, 0.303), pall),
                              ((0, 0.50, 0.0), (0.480, 0.260), pall),
                              ((0, 0.62, 0.0), (0.170, 0.150), pall_dk)], 10, 0.14, 0.72, cap1=False))
    stole(torso, [(0.62, 0.175, 0.095, 0.020, 0.0, gilt), (0.50, 0.285, 0.130, 0.024, 0.05, gilt),
                  (0.30, 0.330, 0.140, 0.026, 0.09, gilt), (0.22, 0.270, 0.135, 0.030, 0.11, gilt),
                  (-0.06, 0.238, 0.128, 0.034, 0.18, gilt)])
    for sx in (-1, 1):                                                         # salt grown on the shoulders
        s = Mesh('prior_art').spike((sx * 0.54, 0.38, -0.02), 0.34, 0.085, pall, salt, rz=-sx * 44, n=4)
        s.spike((sx * 0.38, 0.50, -0.14), 0.25, 0.062, pall, salt, rz=-sx * 16, rx=-22, n=4)
        torso.add(atlas(s, art.PLAIN, 0.3, 0.9))

    # The head: a hood, a black face tipped up to the camera, a bone chin under
    # it and a broad bone mitre over it.
    hood = part().ellipsoid((0, 0.11, -0.04), (0.205, 0.215, 0.175), pall, pall_dk, n=8, m=4, uwrap=8, tw=1.0)
    head = atlas(hood, art.FOLD, -0.1, 0.33)
    face = [(-0.095, -0.065, 0.205), (0.095, -0.065, 0.205), (0.165, 0.085, 0.185),
            (0.135, 0.235, 0.120), (-0.135, 0.235, 0.120), (-0.165, 0.085, 0.185)]
    flat(head, face, void, art.FACE, [(0.22, 1), (0.78, 1), (1, 0.5), (0.9, 0), (0.1, 0), (0, 0.5)],
         cols=[rgb('1c2024'), rgb('1c2024'), void, void, void, void])
    chin = part().ellipsoid((0, -0.085, 0.165), (0.105, 0.052, 0.062), bone, bone_dk, n=6, m=2, uwrap=6, tw=1.0)
    head.add(atlas(chin, art.PLAIN, -0.14, -0.03))

    outline = [(-0.185, 0.205, 0.135), (0.185, 0.205, 0.135), (0.260, 0.480, 0.105),
               (0.000, 0.860, 0.025), (-0.260, 0.480, 0.105)]
    back = [(x, y, -z) for x, y, z in outline]
    st = [(0.14, 1.0), (0.86, 1.0), (1.0, 0.58), (0.5, 0.0), (0.0, 0.58)]
    flat(head, outline, bone, art.MITRE, st, cols=[bone, bone, bone, rgb('f4f0dc'), bone])
    flat(head, [back[1], back[0], back[4], back[3], back[2]], bone_dk, art.MITRE,
         [st[0], st[1], st[2], st[3], st[4]])
    for i, j in ((1, 2), (2, 3), (3, 4), (4, 0), (0, 1)):
        q = [outline[i], back[i], back[j], outline[j]]
        n0 = len(head.faces)
        head.poly_out(q, (0, 0.45, 0), scale_col(bone, 0.86 if (i, j) != (0, 1) else 0.4))
        for f in head.faces[n0:]:
            f[3] = [(55, 55)] * 4
    flat(head, [(-0.048, 0.225, 0.143), (0.048, 0.225, 0.143), (0.036, 0.72, 0.062), (-0.036, 0.72, 0.062)],
         gilt, art.PLAIN, [(0, 1), (1, 1), (1, 0), (0, 0)])                     # the stole's gold, carried up
    flat(head, [(-0.192, 0.205, 0.141), (0.192, 0.205, 0.141), (0.204, 0.265, 0.136), (-0.204, 0.265, 0.136)],
         gilt, art.PLAIN, [(0, 1), (1, 1), (1, 0), (0, 0)])
    for sx in (-1, 1):                                                         # two lappets: this is his back
        q = [(sx * 0.05, -0.20, -0.250), (sx * 0.16, -0.20, -0.240), (sx * 0.13, 0.24, -0.150),
             (sx * 0.05, 0.24, -0.155)]
        flat(head, q if sx < 0 else list(reversed(q)), bone, art.STOLE, [(0.2, 1), (0.8, 1), (0.8, 0.5), (0.2, 0.5)])

    eyes = Mesh(emissive=True)                                                 # corpse-light in the sockets
    for sx in (-1, 1):
        x0, x1 = sx * 0.078 - 0.040, sx * 0.078 + 0.040
        eyes.quad((x0, 0.075, 0.207), (x1, 0.075, 0.207), (x1, 0.140, 0.188), (x0, 0.140, 0.188), glow)

    def arm(col=pall, cuff=lower_c):
        m = part()
        m.limb(0.44, 0.115, 0.135, col, pall_dk, n=6, uwrap=6, tw=1.0)
        m.loft([((0, -0.64, -0.03), (0.195, 0.195), cuff),                      # a bell of a sleeve
                ((0, -0.38, 0.0), (0.140, 0.140), pall_dk)], n=6, cap1=False, uwrap=6, tw=1.0)
        return atlas(m, art.FOLD, -0.66, 0.08)

    def forearm(thick=1.0, reach=0.0):
        m = part()
        m.limb(0.40, 0.052 * thick, 0.046 * thick, bone_dk, bone, n=4, uwrap=4, tw=1.0)
        m.ellipsoid((0, -0.455, 0.0), (0.088, 0.092, 0.076), rgb('f0ecd8'), bone_dk, n=6, m=2, uwrap=6, tw=1.0)
        for k in (-1, 0, 1):
            m.spike((k * 0.05, -0.50, 0.015), 0.17, 0.028, rgb('f0ecd8'), rx=170, rz=k * 22, n=3)
        return atlas(m, art.PLAIN, -0.7, 0.05).rot_z(-reach)                    # bent in toward the body

    staff = part()
    staff.loft([((0, -1.05, 0), (0.0, 0.0), wood),
                ((0, -0.95, 0), (0.036, 0.036), wood),
                ((0, 1.30, 0), (0.034, 0.034), scale_col(wood, 1.3)),
                ((0, 1.36, 0), (0.080, 0.080), verd),
                ((0, 1.44, 0), (0.038, 0.038), verd)], n=5)
    staff.loft([((0, 0.06, 0), (0.0, 0.0), gilt),                              # gold collar above the grip
                ((0, 0.14, 0), (0.080, 0.080), gilt),
                ((0, 0.24, 0), (0.0, 0.0), gilt)], n=4, cap1=False)
    staff.box((-0.30, 1.42, -0.040), (0.30, 1.50, 0.040), verd)
    for x, h in ((-0.27, 0.42), (0.0, 0.62), (0.27, 0.42)):                    # trident tines
        staff.spike((x, 1.47, 0), h, 0.050, verd, salt, n=4)
    for f in staff.faces:
        f[3] = [(55, 55)] * len(f[0])

    orb = Mesh(emissive=True)                                                  # the corpse-light it carries
    orb.ellipsoid((0, 0, 0), (0.11, 0.13, 0.11), rgb('eafff8'), rgb('30d8b8'), n=6, m=3)

    rig('PRIOR', [
        ('ROBE', robe, None, (0, waist, 0)),
        ('TORSO', torso, 'ROBE', (0, 1.34 - waist, 0)),
        ('HEAD', head, 'TORSO', (0, 0.62, 0.03)),
        ('EYES', eyes, 'HEAD', (0, 0, 0)),
        ('ARM_L', arm(), 'TORSO', (-0.50, 0.40, 0)),
        ('FOREARM_L', forearm(), 'ARM_L', (0, -0.44, 0)),
        ('ARM_R', arm(pall, salt), 'TORSO', (0.48, 0.40, 0)),
        ('FOREARM_R', forearm(1.5, reach=22), 'ARM_R', (0, -0.44, 0)),
        ('STAFF', staff, 'FOREARM_R', (-0.167, -0.413, 0.0)),                  # in the middle of the hand
        ('ORB', orb, 'STAFF', (0, 1.72, 0.10)),
        ('SKIRT', skirt, 'ROBE', (0, 0, 0)),
    ], height=2.9, floor_shade=0.85)


# ---------------------------------------------------------------------------
# Props, pickups and projectiles.
# ---------------------------------------------------------------------------
def build_props():
    wood, iron, gold = rgb('5a3c24'), rgb('4a4e56'), rgb('d0a444')

    # The reliquary chest: warm wood bound in gold under a domed lid.
    wood, wood_dk, gold_hi = rgb('7c4a24'), rgb('55301a'), rgb('f2cc66')
    bands = ((-0.56, -0.43, gold), (-0.43, -0.07, wood), (-0.07, 0.07, gold),
             (0.07, 0.43, wood), (0.43, 0.56, gold))

    chest = Mesh('wood', ao=0.65)
    for x0, x1, col in bands:
        chest.quad((x0, 0.06, 0.36), (x1, 0.06, 0.36), (x1, 0.46, 0.36), (x0, 0.46, 0.36), col)
        chest.quad((x1, 0.06, -0.36), (x0, 0.06, -0.36), (x0, 0.46, -0.36), (x1, 0.46, -0.36), scale_col(col, 0.8))
    for sx in (-1, 1):
        chest.poly_out([(sx * 0.56, 0.06, -0.36), (sx * 0.56, 0.06, 0.36), (sx * 0.56, 0.46, 0.36),
                        (sx * 0.56, 0.46, -0.36)], (0, 0.25, 0), wood_dk)
    chest.quad((-0.56, 0.45, 0.36), (0.56, 0.45, 0.36), (0.56, 0.45, -0.36), (-0.56, 0.45, -0.36),
               rgb('8a6420'))                                                  # heaped coin, seen when open
    for x, z, r in ((-0.26, 0.06, 0.15), (0.05, -0.08, 0.19), (0.30, 0.08, 0.13)):
        chest.octa((x, 0.45, z), (r, 0.09, r), gold, top=gold_hi)
    chest.box((-0.59, 0.37, 0.34), (0.59, 0.47, 0.39), gold, top=gold_hi, skip='zy')     # front rim
    chest.box((-0.60, 0.0, -0.40), (0.60, 0.07, 0.40), iron, skip='y')                   # iron foot
    chest.box((-0.11, 0.20, 0.36), (0.11, 0.41, 0.42), gold_hi, skip='z')                # lock plate
    chest.quad((-0.025, 0.24, 0.425), (0.025, 0.24, 0.425), (0.025, 0.34, 0.425), (-0.025, 0.34, 0.425),
               rgb('1a1008'))
    reg('CHEST', chest)

    lid = Mesh('wood', ao=0.85)                                               # pivots on its back edge
    prof = [(0.72, 0.0)]
    for k in range(6):                                                        # (z, y), front to back
        a = math.pi * k / 5
        prof.append((0.36 + 0.36 * math.cos(a), 0.05 + 0.27 * math.sin(a)))
    prof.append((0.0, 0.0))
    mid = (0.0, 0.02, 0.36)
    for x0, x1, col in bands:
        for (z0, y0), (z1, y1) in zip(prof, prof[1:]):
            lit = 0.82 + 0.5 * min(y0, y1)
            lid.poly_out([(x0, y0, z0), (x1, y0, z0), (x1, y1, z1), (x0, y1, z1)],
                         (mid[0] + (x0 + x1) / 2, mid[1], mid[2]), scale_col(col, lit))
    for sx in (-1, 1):
        for (z0, y0), (z1, y1) in zip(prof, prof[1:]):
            lid.poly_out([(sx * 0.56, 0.0, 0.36), (sx * 0.56, y0, z0), (sx * 0.56, y1, z1)],
                         (0, 0.1, 0.36), gold)
    lid.quad((-0.56, 0.0, 0.0), (0.56, 0.0, 0.0), (0.56, 0.0, 0.72), (-0.56, 0.0, 0.72), wood_dk)
    reg('CHEST_LID', lid)

    # One 2 m portcullis section of black iron. The camera only ever sees its
    # +Z face (doors are turned 0 or 90 degrees), so backs are left out. Three
    # heavy spear-headed bars with wide gaps, no capping beam: from above, a
    # broad pale top read as a rail lying on the floor.
    gate = Mesh('metal', ao=0.6)
    iron_dk, iron_lit, tip = rgb('1c161a'), rgb('3a3036'), rgb('6a5a54')
    for i in range(3):
        x = (i - 1) * 2.0 / 3.0
        x0, x1, lo, hi = x - 0.08, x + 0.08, 0.1, 2.15
        gate.poly([(x0, lo, 0.08), (x1, lo, 0.08), (x1, hi, 0.08), (x0, hi, 0.08)], iron_dk,
                  cols=[iron_dk, iron_dk, iron_lit, iron_lit])
        for ex, sx in ((x0, -1), (x1, 1)):
            gate.poly_out([(ex, lo, -0.08), (ex, lo, 0.08), (ex, hi, 0.08), (ex, hi, -0.08)],
                          (x, 1.0, 0.0), rgb('100c10') if sx < 0 else iron_lit)
        gate.prism(4, hi, 2.55, 0.14, 0.0, tip, c0=(x, 0), c1=(x, 0), caps='', phase=math.pi / 4)
    for y in (0.6, 1.7):
        gate.box((-1.0, y - 0.07, -0.07), (1.0, y + 0.07, 0.1), iron_dk, top=iron_lit, skip='zxXy')
    gate.box((-1.0, 0.0, -0.14), (1.0, 0.1, 0.16), rgb('140f12'), top=rgb('2a2226'), skip='zxXy')
    for y in (0.6, 1.7):
        for i in range(3):
            x = (i - 1) * 2.0 / 3.0
            gate.quad((x, y - 0.08, 0.11), (x + 0.08, y, 0.11), (x, y + 0.08, 0.11),
                      (x - 0.08, y, 0.11), tip)
    reg('GATE', gate)

    # A gate on the camera side of its room: a knee-high bar over a lit sill, slung
    # between two posts, so it shuts the way without hiding anyone.
    low = Mesh('metal', ao=1.0)                                               # one 2 m section
    low.box((-1.0, 0.44, -0.12), (1.0, 0.72, 0.12), iron_dk, top=iron_lit, skip='zxXy')
    low.box((-1.0, 0.0, 0.18), (1.0, 0.13, 0.44), rgb('c07828'), top=rgb('ffbc58'), skip='zxXy')  # the sill
    for x in (-0.5, 0.0, 0.5):                                                # heavy links hung on the bar
        low.quad((x, 0.30, 0.13), (x + 0.15, 0.58, 0.13), (x, 0.86, 0.13), (x - 0.15, 0.58, 0.13), tip)
    reg('GATE_LOW', low)
    post = Mesh('metal', ao=0.7)
    post.box((-0.13, 0.0, -0.13), (0.13, 1.25, 0.13), iron_dk, top=iron_lit, skip='zy')
    post.prism(4, 1.25, 1.52, 0.16, 0.0, rgb('c89a58'), caps='', phase=math.pi / 4)
    reg('GATE_POST', post)

    sconce = Mesh(ao=0.8)                                                     # wall torch bracket, faces +Z
    sconce.box((-0.05, -0.34, 0.0), (0.05, -0.26, 0.26), iron)
    sconce.prism(5, -0.36, 0.0, 0.05, 0.11, iron, c0=(0, 0.26), c1=(0, 0.26))
    reg('SCONCE', sconce)

    flame = Mesh(emissive=True)                                               # a licking teardrop
    hot, mid, cool = rgb('fff4c8'), rgb('ffb030'), rgb('e8480c')
    flame.loft([((0, 0.00, 0), (0.0, 0.0), mid),
                ((0, 0.06, 0), (0.13, 0.13), mid),
                ((0.01, 0.20, 0.01), (0.15, 0.15), mid),
                ((0.03, 0.36, 0.0), (0.09, 0.09), cool),
                ((0.05, 0.56, 0.02), (0.0, 0.0), rgb('a82408'))], n=5, cap1=False)
    flame.loft([((0, 0.04, 0), (0.0, 0.0), hot),
                ((0, 0.10, 0), (0.07, 0.07), hot),
                ((0.01, 0.24, 0), (0.05, 0.05), rgb('ffe890')),
                ((0.02, 0.34, 0), (0.0, 0.0), mid)], n=4, cap1=False)
    reg('FLAME', flame)

    # Pickups.
    # A round drop of heart's blood: pale where the light catches it, deep crimson below.
    orb = Mesh(emissive=True)
    orb.ellipsoid((0, 0, 0), (0.15, 0.17, 0.15), rgb('ffc4b4'), rgb('b00c1c'), n=6, m=3)
    reg('ORB', orb)

    flask = Mesh(ao=0.8)
    flask.prism(6, 0.0, 0.26, 0.15, 0.15, rgb('c02030'), top=rgb('e04050'))
    flask.prism(6, 0.26, 0.40, 0.15, 0.06, rgb('90b0c0'), caps='')
    flask.prism(6, 0.40, 0.50, 0.07, 0.07, rgb('7a5a3a'))
    reg('FLASK', flask)

    # Loot is centred on its origin and always turned toward the camera by the
    # renderer. Mid values and a gold or bronze second colour keep the shape
    # readable once the rarity tint is mixed in.
    steel, steel_hi, steel_dk = rgb('8a93a8'), rgb('c2c8d6'), rgb('474e62')
    grip, bronze = rgb('4a2a1a'), rgb('96703c')

    it_weapon = Mesh('metal', ao=1.0)
    it_weapon.octa((0, -0.40, 0), (0.07, 0.07, 0.055), gold)
    it_weapon.box((-0.04, -0.36, -0.035), (0.04, -0.17, 0.035), grip, skip='Yy')
    it_weapon.box((-0.23, -0.17, -0.05), (0.23, -0.09, 0.05), gold)
    it_weapon.taper(-0.09, 0.29, 0.19, 0.05, 0.16, 0.04, steel_hi, caps='')
    it_weapon.taper(0.29, 0.47, 0.16, 0.04, 0.0, 0.0, steel_hi, caps='')
    it_weapon.quad((-0.02, -0.08, 0.028), (0.02, -0.08, 0.028), (0.02, 0.28, 0.028), (-0.02, 0.28, 0.028),
                   steel_dk)
    reg('ITEM_WEAPON', it_weapon)

    it_armor = Mesh('metal', ao=0.85)
    it_armor.taper(-0.27, -0.04, 0.32, 0.20, 0.40, 0.22, steel, caps='y')      # waist
    it_armor.taper(-0.04, 0.17, 0.40, 0.22, 0.50, 0.22, steel_hi)              # chest
    for sx in (-1, 1):
        it_armor.taper(0.17, 0.27, 0.14, 0.18, 0.08, 0.12, steel, c0=(sx * 0.17, 0), top=steel_hi)   # neck between
        it_armor.taper(0.02, 0.23, 0.22, 0.26, 0.13, 0.18, steel_dk, c0=(sx * 0.32, 0),
                       c1=(sx * 0.30, 0), top=steel_hi)                        # pauldron
        it_armor.quad((sx * 0.32 - 0.11, 0.02, 0.135), (sx * 0.32 + 0.11, 0.02, 0.135),
                      (sx * 0.32 + 0.095, 0.08, 0.125), (sx * 0.32 - 0.095, 0.08, 0.125), gold)
    it_armor.box((-0.18, -0.30, -0.12), (0.18, -0.21, 0.12), grip, skip='y')
    it_armor.quad((0, -0.07, 0.118), (0.09, 0.05, 0.118), (0, 0.15, 0.118), (-0.09, 0.05, 0.118), gold)
    reg('ITEM_ARMOR', it_armor)

    it_charm = Mesh('metal', ao=1.0)
    for sx in (-1, 1):                                                         # the cord, a V
        it_charm.poly_out([(sx * 0.02, 0.02, 0), (sx * 0.09, 0.05, 0), (sx * 0.27, 0.39, 0),
                           (sx * 0.19, 0.41, 0)], (0, 0, -1), bronze)
    hexa = [(0.23 * math.sin(math.pi * k / 3), -0.14 + 0.23 * math.cos(math.pi * k / 3)) for k in range(6)]
    for k in range(6):
        (ax, ay), (bx, by) = hexa[k], hexa[(k + 1) % 6]
        it_charm.poly_out([(0, -0.14, 0.05), (ax, ay, 0.05), (bx, by, 0.05)], (0, -0.14, -1), gold)
        it_charm.poly_out([(ax, ay, 0.05), (bx, by, 0.05), (bx, by, -0.05), (ax, ay, -0.05)],
                          (0, -0.14, 0), bronze)
    it_charm.octa((0, -0.14, 0.06), (0.12, 0.14, 0.07), rgb('dfe4f4'), top=rgb('ffffff'))
    reg('ITEM_CHARM', it_charm)

    # Projectiles (unlit so they glow in the dark).
    spit = Mesh(emissive=True)
    spit.octa((0, 0, 0), (0.2, 0.2, 0.3), rgb('b8e040'), top=rgb('f0ffa0'))
    reg('SPIT', spit)


    lance = Mesh(emissive=True)                                               # flies along +Z
    hot, core = rgb('ff7a1e'), rgb('fff0b0')
    tip, tail = (0, 0, 0.9), (0, 0, -0.7)
    ring = [(0.16, 0, 0.15), (0, 0.16, 0.15), (-0.16, 0, 0.15), (0, -0.16, 0.15)]
    for i in range(4):
        j = (i + 1) % 4
        lance.poly([ring[i], ring[j], tip], hot, cols=[hot, hot, core])
        lance.poly([ring[j], ring[i], tail], hot, cols=[hot, hot, rgb('a02808')])
    reg('LANCE', lance)


# ---------------------------------------------------------------------------
# Crypt furniture. None of it has collision: free-standing pieces stand on
# pillar tiles, the rest sits on wall tops or hangs from walls.
# ---------------------------------------------------------------------------
def build_decor():
    iron, iron_hi, ember = rgb('2e3138'), rgb('6a7080'), rgb('ff8a2a')
    stone, stone_dk, stone_hi = rgb('8f9388'), rgb('4c5250'), rgb('c4c8b8')
    bone, bone_dk, wax = rgb('e2dcc2'), rgb('8c8468'), rgb('e8dcb0')
    clay, clay_dk = rgb('8a4a2c'), rgb('4a2418')

    brazier = Mesh('metal')                                                   # stands on a plinth
    brazier.loft([((0, 0.52, 0), (0.10, 0.10), iron),
                  ((0, 0.62, 0), (0.30, 0.30), iron),
                  ((0, 0.84, 0), (0.46, 0.46), iron_hi),
                  ((0, 0.90, 0), (0.48, 0.48), iron_hi),
                  ((0, 0.86, 0), (0.40, 0.40), rgb('5a1c0a')),
                  ((0, 0.80, 0), (0.0, 0.0), ember)], n=8, cap1=False)
    for k in range(3):
        a = math.radians(90 + 120 * k)
        brazier.spike((math.cos(a) * 0.36, 0.0, math.sin(a) * 0.36), 0.66, 0.045, iron, iron_hi,
                      rx=math.degrees(math.sin(a)) * 0.42, rz=-math.degrees(math.cos(a)) * 0.42, n=4)
    brazier.loft([((0, 0.26, 0), (0.24, 0.24), iron), ((0, 0.31, 0), (0.24, 0.24), iron_hi)], n=6, cap1=False)
    reg('BRAZIER', brazier)

    sarc = Mesh('stone', ao=0.6)                                              # long axis along Z
    sarc.taper(0.0, 0.09, 1.06, 2.14, 1.00, 2.08, stone_dk)                   # a low tomb: nobody
    sarc.taper(0.09, 0.36, 0.86, 1.94, 0.94, 2.02, stone)                      # hides behind it
    sarc.taper(0.36, 0.46, 1.04, 2.12, 0.92, 2.00, stone_hi)
    sarc.ellipsoid((0, 0.49, -0.08), (0.24, 0.11, 0.66), stone_hi, stone, n=6, m=3)     # effigy
    sarc.ellipsoid((0, 0.54, 0.66), (0.15, 0.11, 0.16), stone_hi, stone, n=6, m=3)
    reg('SARCOPHAGUS', sarc)

    statue = Mesh('stone', ao=0.55)                                           # a hooded mourner
    statue.taper(0.0, 0.16, 1.10, 1.10, 1.02, 1.02, stone_dk)
    statue.taper(0.16, 0.50, 0.90, 0.90, 0.86, 0.86, stone)
    statue.loft([((0, 0.50, 0), (0.40, 0.36), stone_dk),
                 ((0, 1.10, 0), (0.30, 0.26), stone),
                 ((0, 1.70, 0.01), (0.27, 0.21), stone),
                 ((0, 2.00, 0.02), (0.34, 0.23), stone_hi),
                 ((0, 2.10, 0.03), (0.13, 0.12), stone)], n=8, cap1=True)
    statue.loft([((0, 2.06, 0.03), (0.17, 0.17), front(stone, stone_dk)),
                 ((0, 2.22, 0.05), (0.20, 0.21), front(stone_hi, rgb('20242a'))),
                 ((0, 2.38, 0.02), (0.15, 0.18), stone_hi),
                 ((0, 2.48, -0.04), (0.0, 0.0), stone)], n=8, cap1=False)
    statue.ellipsoid((0, 1.52, 0.24), (0.13, 0.10, 0.10), stone_hi, stone, n=6, m=2)     # clasped hands
    for sx in (-1, 1):
        arm = Mesh()
        arm.limb(0.52, 0.10, 0.08, stone, stone_dk, n=5)
        statue.add(arm.rot_x(-38).rot_z(sx * 14).move(sx * 0.30, 1.94, 0.04))
    reg('STATUE', statue)

    def banner(name, field, field_dk, device):
        m = Mesh('cloth', ao=0.8, crease=80)
        m.box((-0.56, 1.96, 0.02), (0.56, 2.03, 0.09), rgb('4a3a24'))
        cols, rows, w, top, length = 4, 4, 0.92, 1.97, 1.75
        def pt(i, j):
            u, t = i / cols, j / rows
            y = top - t * length - (0.16 if (j == rows and i % 2 == 0) else 0.0)
            return ((u - 0.5) * w, y, 0.05 + 0.03 * math.sin(u * math.pi * 2 + t * 4))
        def col(i, j):
            u, t = i / cols, j / rows
            c = mix(field, field_dk, t)
            if i == 2 and j in (1, 2):
                c = device                                                    # the order's mark
            elif i in (0, cols):
                c = mix(c, device, 0.55)                                      # trimmed edges
            return c
        for j in range(rows):
            for i in range(cols):
                m.poly([pt(i, j + 1), pt(i + 1, j + 1), pt(i + 1, j), pt(i, j)], field,
                       cols=[col(i, j + 1), col(i + 1, j + 1), col(i + 1, j), col(i, j)])
        reg(name, m)
    banner('BANNER_A', rgb('8c2218'), rgb('3a0c0a'), rgb('e0b04a'))
    banner('BANNER_B', rgb('2f5a70'), rgb('0e1c28'), rgb('b9e0d0'))

    candles = Mesh('bone', ao=0.8)
    spots = [(-0.14, 0.02, 0.34), (0.10, -0.06, 0.24), (0.02, 0.14, 0.46)]
    for x, z, h in spots:
        candles.loft([((x, 0.0, z), (0.075, 0.075), bone_dk),
                      ((x, 0.03, z), (0.045, 0.045), wax),
                      ((x, h, z), (0.040, 0.040), wax)], n=5, cap1=True)
    reg('CANDLES', candles)
    flames = Mesh(emissive=True)
    for x, z, h in spots:
        flames.octa((x, h + 0.07, z), (0.035, 0.08, 0.035), rgb('ffb030'), top=rgb('fff4c8'))
    reg('CANDLE_FLAMES', flames)

    bones = Mesh('bone', ao=0.7)
    bones.ellipsoid((0.0, 0.13, 0.0), (0.13, 0.13, 0.15), bone, bone_dk, n=6, m=3)
    bones.box((-0.07, 0.0, 0.06), (0.07, 0.07, 0.17), bone_dk)
    for sx in (-1, 1):
        bones.box((sx * 0.055 - 0.03, 0.10, 0.125), (sx * 0.055 + 0.03, 0.16, 0.152), rgb('18120e'), skip='z')
    for ang, x, z, ln in ((25, 0.30, 0.10, 0.46), (-50, -0.28, 0.18, 0.40), (80, 0.05, -0.30, 0.50), (-15, -0.2, -0.22, 0.34)):
        b = Mesh()
        b.box((-ln / 2, 0.0, -0.03), (ln / 2, 0.055, 0.03), bone)
        b.box((-ln / 2 - 0.03, 0.0, -0.05), (-ln / 2 + 0.03, 0.07, 0.05), bone)
        b.box((ln / 2 - 0.03, 0.0, -0.05), (ln / 2 + 0.03, 0.07, 0.05), bone)
        bones.add(b.rot_y(ang).move(x, 0, z))
    reg('BONES', bones)

    # Low broken flags in floor values: irregular five-sided slabs, never cubes.
    grit, grit_top = rgb('4a4b47'), rgb('6c6e66')
    rubble = Mesh('stone', ao=0.8)
    for x, z, r, h, turn in ((0.0, 0.0, 0.30, 0.10, 0.3), (0.38, 0.14, 0.18, 0.06, 1.4),
                             (-0.32, 0.22, 0.16, 0.08, 2.2), (0.12, -0.34, 0.21, 0.05, 0.9),
                             (-0.30, -0.24, 0.11, 0.06, 4.0)):
        base, top = [], []
        for k in range(5):
            a = turn + 2 * math.pi * k / 5
            j = r * (1.0, 0.68, 1.15, 0.8, 0.95)[(k + int(turn * 3)) % 5]
            px, pz = x + math.sin(a) * j, z + math.cos(a) * j
            base.append((px, 0.0, pz))
            top.append((x + (px - x) * 0.66, h * (1.0 + 0.3 * math.sin(a)), z + (pz - z) * 0.66))
        for k in range(5):
            n = (k + 1) % 5
            rubble.quad(base[k], base[n], top[n], top[k], grit)
        rubble.poly(top, grit_top)
    reg('RUBBLE', rubble)

    urn = Mesh('stone', ao=0.75)
    urn.loft([((0, 0.0, 0), (0.12, 0.12), clay_dk),
              ((0, 0.10, 0), (0.21, 0.21), clay),
              ((0, 0.30, 0), (0.25, 0.25), clay),
              ((0, 0.46, 0), (0.15, 0.15), clay_dk),
              ((0, 0.54, 0), (0.12, 0.12), clay),
              ((0, 0.60, 0), (0.17, 0.17), rgb('c8a070')),
              ((0, 0.57, 0), (0.10, 0.10), rgb('140c08'))], n=8, cap0=True, cap1=True)
    reg('URN', urn)


# ---------------------------------------------------------------------------
# Flat shapes laid on the floor: shadows, attack telegraphs, slashes, beams.
# They are tinted at draw time, so the mesh itself is white; vertex alpha
# shapes the falloff.
# ---------------------------------------------------------------------------
def build_decals():
    W = (255, 255, 255)
    N = 16

    def ring_pt(i, r, n=N, y=0.0):
        a = 2 * math.pi * i / n
        return (math.sin(a) * r, y, math.cos(a) * r)

    def bands(mesh, stops, n=24, a0=0.0, a1=2 * math.pi):
        """Concentric bands between (radius, alpha) stops, over an angle range."""
        def pt(i, r):
            a = a0 + (a1 - a0) * i / n
            return (math.sin(a) * r, 0.0, math.cos(a) * r)
        for (r0, al0), (r1, al1) in zip(stops, stops[1:]):
            for i in range(n):
                if r0 == 0:
                    mesh.poly([pt(i, 0), pt(i, r1), pt(i + 1, r1)], W, alphas=[al0, al1, al1])
                else:
                    mesh.poly([pt(i, r0), pt(i, r1), pt(i + 1, r1), pt(i + 1, r0)], W, alphas=[al0, al1, al1, al0])
        return mesh

    # Area warning: a bright rim just inside, feathered inward, and a soft edge.
    reg('DISC', bands(Mesh(emissive=True), [(0.55, 0), (0.92, 255), (1.0, 0)], n=16))

    soft = Mesh(emissive=True)                                                # opaque centre, clear rim
    for i in range(N):
        soft.poly([(0, 0, 0), ring_pt(i, 1), ring_pt(i + 1, 1)], W, alphas=[255, 0, 0])
    reg('DISC_SOFT', soft)

    spot = Mesh(emissive=True)                                                # the same in 8, for halos and trails
    for i in range(8):
        spot.poly([(0, 0, 0), ring_pt(i, 1.04, 8), ring_pt(i + 1, 1.04, 8)], W, alphas=[255, 0, 0])
    reg('SPOT', spot)

    # A line of light with soft edges on both sides; the small one is for rings
    # under about a metre and a half.
    reg('RING', bands(Mesh(emissive=True), [(0.70, 0), (0.90, 255), (1.0, 0)], n=18))
    reg('RING_S', bands(Mesh(emissive=True), [(0.70, 0), (0.90, 255), (1.0, 0)], n=12))

    def front_fill(mesh, n, a0, a1, r0=0.0):
        """A wind-up's growing fill: clear at the centre (from `r0` out, so the
        invisible middle costs no fill), rising to its own bright leading edge."""
        body = (255, 165, 150)

        def pt(i, r):
            a = a0 + (a1 - a0) * i / n
            return (math.sin(a) * r, 0.0, math.cos(a) * r)
        for i in range(n):
            if r0 == 0:
                mesh.poly([pt(i, 0), pt(i, 0.93), pt(i + 1, 0.93)], W, cols=[body, W, W], alphas=[0, 255, 255])
            else:
                mesh.poly([pt(i, r0), pt(i, 0.93), pt(i + 1, 0.93), pt(i + 1, r0)], W, cols=[body, W, W, body],
                          alphas=[0, 255, 255, 0])
            mesh.poly([pt(i, 0.93), pt(i, 1.0), pt(i + 1, 1.0), pt(i + 1, 0.93)], W, alphas=[255, 0, 0, 255])
        return mesh

    reg('DISC_WAVE', front_fill(Mesh(emissive=True), 12, 0.0, 2 * math.pi, 0.55))

    # Enemy danger on the floor: a hot red-orange edge round a pale centre line,
    # well to the red of the hero's ember. The colours are baked, so the game's
    # tint only sets how strongly the mark shows.
    hot, pale = rgb('ff3c16'), rgb('ffc8ae')

    def edge(mesh, n, a0, a1, stops):
        """Bands between (radius, colour, alpha) stops over an angle range."""
        def pt(i, r):
            a = a0 + (a1 - a0) * i / n
            return (math.sin(a) * r, 0.0, math.cos(a) * r)
        for (r0, c0, al0), (r1, c1, al1) in zip(stops, stops[1:]):
            for i in range(n):
                mesh.poly([pt(i, r0), pt(i, r1), pt(i + 1, r1), pt(i + 1, r0)], W,
                          cols=[c0, c1, c1, c0], alphas=[al0, al1, al1, al0])
        return mesh

    def rim_stops(reach):
        """An edge about 0.17 m thick that ends exactly on the reach (metres)."""
        return [(1 - 0.32 / reach, hot, 0), (1 - 0.15 / reach, hot, 255), (1 - 0.085 / reach, pale, 255),
                (1.0, hot, 30)]

    reg('WARN_RING', edge(Mesh(emissive=True), 18, 0.0, 2 * math.pi, rim_stops(3.0)))

    def sector(half, segs, reach):
        """Melee warning pointing +Z, `half` degrees each way: the rim and both
        sides of the true sector, each ending on what the rules test."""
        mesh = edge(Mesh(emissive=True), segs, math.radians(-half), math.radians(half), rim_stops(reach))
        for s in (-1, 1):
            a = math.radians(s * half)

            def pt(r, inset):                     # `inset` metres in from the side
                off = -s * inset / reach
                return (math.sin(a) * r + math.cos(a) * off, 0.0, math.cos(a) * r - math.sin(a) * off)
            stops = ((0.0, hot, 30), (0.07, pale, 255), (0.13, hot, 255), (0.26, hot, 0))
            for (x0, c0, k0), (x1, c1, k1) in zip(stops, stops[1:]):
                mesh.poly([pt(0.14, x0), pt(0.97, x0), pt(0.97, x1), pt(0.14, x1)], W, cols=[c0, c0, c1, c1],
                          alphas=[k0 // 3, k0, k1, k1 // 3])
        return mesh

    def sector_fill(segs, half, r0):
        """What grows inside it: the whole sector, brightest toward its front."""
        stops = [(r0, W, 110), (0.72, W, 170), (0.95, W, 255), (1.0, W, 0)]
        return edge(Mesh(emissive=True), segs, math.radians(-half), math.radians(half), stops)

    # The three melee arcs, matching the cosines the rules test against.
    for name, half, segs, reach in (('', 55, 6, 2.98), ('_BRUTE', 65, 7, 3.15),    # husk strike, brute swipe
                                    ('_CLEAVE', 80, 12, 5.25)):                    # the Prior's cleave
        reg('CONE' + name, sector(half, segs, reach))
        reg('CONE_FILL' + name, sector_fill(segs, half, 0.22 if name == '_CLEAVE' else 0.06))

    # A wader's wake: two broken arcs at its flanks and behind, never a full ring.
    wake = Mesh(emissive=True)
    for a0, a1 in ((50, 158), (-158, -50)):
        for i in range(6):
            def pt(k, r):
                a = math.radians(a0 + (a1 - a0) * k / 6)
                return (math.sin(a) * r, 0.0, math.cos(a) * r)
            for (r0, al0), (r1, al1) in (((0.72, 0), (0.93, 255)), ((0.93, 255), (1.05, 0))):
                k0, k1 = math.sin(math.pi * (i + 0.25) / 6.5), math.sin(math.pi * (i + 1.25) / 6.5)
                wake.poly([pt(i, r0), pt(i, r1), pt(i + 1, r1), pt(i + 1, r0)], W,
                          alphas=[int(al0 * k0), int(al1 * k0), int(al1 * k1), int(al0 * k1)])
    reg('WAKE', wake)

    # Cinder Sweep's ring of fire: a white-hot inner rim burning out to red.
    fire = Mesh(emissive=True)
    stops = [(0.70, (255, 140, 40), 0), (0.79, (255, 238, 160), 255), (0.87, (255, 125, 25), 170),
             (1.0, (200, 35, 5), 0)]
    for (r0, c0, al0), (r1, c1, al1) in zip(stops, stops[1:]):
        for i in range(18):
            fire.poly([ring_pt(i, r0, 18), ring_pt(i, r1, 18), ring_pt(i + 1, r1, 18), ring_pt(i + 1, r0, 18)], W,
                      cols=[c0, c1, c1, c0], alphas=[al0, al1, al1, al0])
    reg('FIRE_RING', fire)

    # A lick of flame: a flat, ragged, forked tongue that is turned to the camera,
    # 1 tall, with a hot heart and see-through red edges.
    lick = Mesh(emissive=True)

    def tongue_of(pts, heart, core, edge, al_heart, al_edge):
        for i in range(len(pts)):
            p, q = pts[i], pts[(i + 1) % len(pts)]
            lick.poly([(heart[0], heart[1], 0), (p[0], p[1], 0), (q[0], q[1], 0)], core,
                      cols=[core, edge, edge], alphas=[al_heart, al_edge, al_edge])

    tongue_of([(0.0, -0.02), (0.20, 0.08), (0.26, 0.25), (0.15, 0.44), (0.25, 0.70), (0.05, 0.60),
               (0.07, 1.02), (-0.13, 0.72), (-0.14, 0.52), (-0.29, 0.38), (-0.22, 0.12)],
              (0.0, 0.24), rgb('ffa828'), rgb('e0400a'), 250, 120)
    tongue_of([(0.0, 0.05), (0.13, 0.18), (0.04, 0.35), (0.04, 0.58), (-0.11, 0.33), (-0.12, 0.17)],
              (0.0, 0.18), rgb('fff6cc'), rgb('ffc040'), 255, 200)
    reg('LICK', lick)

    # The Prior's bolt, turned to the camera with +Z along its flight: a round
    # core, white to teal to nothing, drawn out behind into a short tail.
    bolt = Mesh(emissive=True)
    white, teal = rgb('f4fffc'), rgb('38e8c4')

    def bolt_pt(i, r, tail):
        a = math.pi * i / 3
        if i % 6 == 3:
            return (0.0, 0.0, -tail)
        return (math.sin(a) * r, 0.0, math.cos(a) * r)

    for i in range(6):
        i0, i1 = bolt_pt(i, 0.19, 0.50), bolt_pt(i + 1, 0.19, 0.50)
        o0, o1 = bolt_pt(i, 0.40, 1.05), bolt_pt(i + 1, 0.40, 1.05)
        bolt.poly([(0, 0, 0), i0, i1], white, cols=[white, teal, teal], alphas=[255, 245, 245])
        bolt.poly([i0, o0, o1, i1], teal, alphas=[245, 0, 0, 245])
    reg('BOLT', bolt)

    # Sword slash: a crescent covering 150 degrees. Only its outer edge is
    # bright, a thin pale line at the leading end; it thins to nothing toward the
    # inner side and the tail, so the figures behind it still show.
    slash = Mesh(emissive=True)
    seg = 9
    ember, mid, lead = rgb('c04008'), rgb('f08428'), rgb('ffe8b0')

    def cross(t):
        a = math.radians(-75 + 150 * t)
        w = t ** 1.3 * (1.0 - 0.65 * max(0.0, (t - 0.86) / 0.14))    # the tail is long and faint
        r_in = 1 - 0.46 * math.sin(math.pi * min(0.94, t) ** 0.9)
        return [((math.sin(a) * r, 0, math.cos(a) * r), col, int(al * w))
                for r, col, al in ((r_in, ember, 0), (1 - (1 - r_in) * 0.45, mid, 155), (0.945, lead, 255),
                                   (1.0, lead, 240), (1.05, mid, 0))]

    for i in range(seg):
        c0, c1 = cross(i / seg), cross((i + 1) / seg)
        for k in range(4):
            quad = [c0[k], c0[k + 1], c1[k + 1], c1[k]]
            slash.poly([q[0] for q in quad], W, cols=[q[1] for q in quad], alphas=[q[2] for q in quad])
    reg('SLASH', slash)

    # An enemy's blow: the same crescent, thinner (less to blend at a cleave's
    # reach) and white, so that the tint alone colours it. Its outer edge is the
    # solid part.
    foe = Mesh(emissive=True)

    def foe_cross(t):
        a = math.radians(-75 + 150 * t)
        w = math.sin(math.pi * t ** 1.5) ** 0.6
        r_in = 1 - 0.34 * math.sin(math.pi * t)
        return [((math.sin(a) * r, 0, math.cos(a) * r), int(al * w))
                for r, al in ((r_in, 0), (1 - (1 - r_in) * 0.45, 150), (0.965, 255), (1.04, 0))]

    for i in range(seg):
        c0, c1 = foe_cross(i / seg), foe_cross((i + 1) / seg)
        for k in range(3):
            quad = [c0[k], c0[k + 1], c1[k + 1], c1[k]]
            foe.poly([q[0] for q in quad], W, alphas=[q[1] for q in quad])
    reg('SLASH_FOE', foe)

    # The spitter's shot, turned to the camera with +Z along its flight: a round
    # soft glob, pale at the heart, with a short tail.
    glob = Mesh(emissive=True)
    heart, body = rgb('ffffee'), rgb('98cc30')

    def glob_pt(i, r, tail):
        a = math.pi * i / 4
        if i % 8 == 4:
            return (0.0, 0.0, -tail)
        return (math.sin(a) * r, 0.0, math.cos(a) * r)

    for i in range(8):
        i0, i1 = glob_pt(i, 0.13, 0.24), glob_pt(i + 1, 0.13, 0.24)
        o0, o1 = glob_pt(i, 0.31, 0.80), glob_pt(i + 1, 0.31, 0.80)
        glob.poly([(0, 0, 0), i0, i1], heart, cols=[heart, body, body], alphas=[255, 225, 225])
        glob.poly([i0, o0, o1, i1], body, alphas=[225, 0, 0, 225])
    reg('GLOB', glob)

    # Floor strips: 1 wide, 1 long along +Z. Each entry of `parts` is a run of
    # (x, alpha, colour) across the strip; `zs` is (z, alpha) along it. Gaps
    # between runs cost nothing.
    def lane(name, parts, zs):
        strip = Mesh(emissive=True)
        for xs in parts:
            for (x0, al0, c0), (x1, al1, c1) in zip(xs, xs[1:]):
                for (z0, k0), (z1, k1) in zip(zs, zs[1:]):
                    strip.poly([(x0, 0, z0), (x0, 0, z1), (x1, 0, z1), (x1, 0, z0)], W, cols=[c0, c0, c1, c1],
                               alphas=[int(al0 * k0), int(al0 * k1), int(al1 * k1), int(al1 * k0)])
        reg(name, strip)

    both_ends = [(0.0, 0.0), (0.10, 1.0), (0.75, 0.8), (1.0, 0.0)]
    # Charge lane, the hit's whole width from -0.5 to 0.5: an edge line down each
    # side, running solid to the far end where LANE_BAR joins them.
    lane('STRIP', [[(-0.5, 20, hot), (-0.478, 255, hot), (-0.458, 255, pale), (-0.436, 255, hot), (-0.40, 0, hot)],
                   [(0.40, 0, hot), (0.436, 255, hot), (0.458, 255, pale), (0.478, 255, hot), (0.5, 20, hot)]],
         [(0.0, 0.0), (0.12, 1.0), (1.0, 1.0)])
    # The ground between them, thinner toward his own feet.
    lane('LANE_FILL', [[(-0.47, 255, W), (0.47, 255, W)]], [(0.0, 0.3), (0.35, 0.8), (1.0, 1.0)])
    # Aim line: a pale core in red-orange, with soft sides.
    lane('AIM', [[(-0.5, 0, hot), (-0.24, 255, hot), (0.0, 255, pale), (0.24, 255, hot), (0.5, 0, hot)]], both_ends)
    # A plain line with soft sides (the hero's own marks).
    side = (255, 120, 90)
    lane('LINE', [[(-0.5, 0, side), (0.0, 255, W), (0.5, 0, side)]], both_ends)
    # The part that grows with a wind-up: a band filled in, brightest at its
    # advancing front.
    lane('FILL', [[(-0.5, 0, W), (-0.40, 255, W), (0.40, 255, W), (0.5, 0, W)]], [(0.0, 0.0), (0.85, 1.0), (1.0, 0.0)])

    # The far end of the lane: 1 wide, in metres along z, ending on z = 0.
    bar = Mesh(emissive=True)
    stops = ((-0.30, hot, 0), (-0.17, hot, 255), (-0.09, pale, 255), (0.0, hot, 60))
    for (z0, c0, al0), (z1, c1, al1) in zip(stops, stops[1:]):
        bar.poly([(-0.5, 0, z0), (-0.5, 0, z1), (0.5, 0, z1), (0.5, 0, z0)], W, cols=[c0, c1, c1, c0],
                 alphas=[al0, al1, al1, al0])
    reg('LANE_BAR', bar)

    # A chevron pointing along +Z: 1 wide, its stroke and rise in metres.
    chevron = Mesh(emissive=True)
    for s in (-1, 1):
        chevron.poly([(0.5 * s, 0, 0.0), (0.0, 0, 0.42), (0.0, 0, 0.18), (0.5 * s, 0, -0.24)], W,
                     alphas=[110, 255, 255, 110])
    reg('CHEVRON', chevron)

    # Light shaft (loot, portal, level-up): two crossed upright planes, soft at
    # the sides and fading toward the top.
    beam = Mesh(emissive=True)
    for ang in (0, 90):
        b = Mesh(emissive=True)
        for x0, x1, al0, al1 in ((-0.6, 0.0, 0, 255), (0.0, 0.6, 255, 0)):
            quad = [(x0, 0, 0), (x1, 0, 0), (x1, 1, 0), (x0, 1, 0)]
            b.poly(quad, W, alphas=[al0, al1, 0, 0])
            b.poly([quad[1], quad[0], quad[3], quad[2]], W, alphas=[al1, al0, 0, 0])
        beam.add(b.rot_y(ang + 45))
    reg('BEAM', beam)

    # Fire wave: an upright crescent that travels along +Z, white-hot at the
    # floor, burning out at its top and its two tips.
    wave = Mesh(emissive=True)
    seg = 6
    hot, core = rgb('ff6a14'), rgb('ffe890')

    def tongue(i):
        a = math.radians(-70 + 140 * i / seg)
        k = 0.35 + 0.65 * math.sin(math.pi * i / seg)
        x, z = math.sin(a), math.cos(a) - 0.6
        return [((x, 0.0, z), core, int(255 * k)), ((x * 0.96, 0.45 * k + 0.1, z - 0.08), hot, int(220 * k)),
                ((x * 0.9, 1.15 * k, z - 0.24), rgb('c02808'), 0)]

    for i in range(seg):
        c0, c1 = tongue(i), tongue(i + 1)
        for k in range(2):
            quad = [c0[k], c1[k], c1[k + 1], c0[k + 1]]
            for q in (quad, [quad[1], quad[0], quad[3], quad[2]]):
                wave.poly([v[0] for v in q], hot, cols=[v[1] for v in q], alphas=[v[2] for v in q])
    reg('WAVE', wave)



def build_all():
    build_player()
    build_husk()
    build_spitter()
    build_brute()
    build_prior()
    build_props()
    build_decor()
    build_decals()


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else 'build/gen'
    os.makedirs(out, exist_ok=True)
    build_all()
    report, tris, verts = write_c(MESHES, RIGS, os.path.join(out, 'meshes.c'), os.path.join(out, 'meshes.h'))
    by_rig = {}
    for name, t, _ in report:
        for rig_name, _ in RIGS:
            if name.startswith(rig_name + '_'):
                by_rig[rig_name] = by_rig.get(rig_name, 0) + t
    print('gen_meshes: %d meshes, %d triangles, %d vertices (%s)'
          % (len(report), tris, verts, ', '.join('%s %d' % kv for kv in by_rig.items())))


if __name__ == '__main__':
    main()
