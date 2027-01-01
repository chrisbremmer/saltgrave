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
def build_player():
    cloth, cloth_dk, cloth_hi = rgb('a3261a'), rgb('4a0f0d'), rgb('d2452c')
    steel, steel_dk, steel_hi = rgb('8b93a2'), rgb('474d5a'), rgb('d3d9e2')
    leather, leather_dk, gold = rgb('4a3324'), rgb('2a1c15'), rgb('e0b04a')
    void, coal = rgb('0a0606'), rgb('ffe890')

    torso = Mesh('metal')
    torso.loft([((0, -0.03, 0), (0.200, 0.150), front(steel_dk, cloth)),
                ((0, 0.14, 0), (0.215, 0.160), front(steel, cloth_hi)),
                ((0, 0.30, 0.01), (0.275, 0.195), front(steel_hi, rgb('ffd27a'))),   # tabard mark
                ((0, 0.43, 0.0), (0.265, 0.180), front(steel, cloth_hi)),
                ((0, 0.50, 0.0), (0.130, 0.115), steel_dk)], n=8, sq=0.86)
    torso.loft([((0, 0.47, 0), (0.150, 0.130), gold),                          # gorget
                ((0, 0.56, 0), (0.120, 0.110), steel_dk)], n=8, cap1=False)
    for sx in (-1, 1):                                                         # pauldrons
        torso.dome((sx * 0.350, 0.385, 0.0), (0.200, 0.165, 0.195), steel_hi, steel, n=6, steps=2)
        torso.dome((sx * 0.362, 0.375, 0.0), (0.222, 0.050, 0.216), gold, gold, n=6, steps=1)

    hips = Mesh('cloth')
    hips.loft([((0, -0.05, 0), (0.215, 0.165), leather_dk),                    # belt
               ((0, 0.05, 0), (0.220, 0.168), leather)], n=8, sq=0.86, cap1=False)
    hips.box((-0.055, -0.045, 0.150), (0.055, 0.045, 0.185), gold)             # buckle
    hips.loft([((0, -0.40, 0), (0.300, 0.250), front(cloth_dk, gold, cloth_dk)),   # skirts
               ((0, -0.34, 0), (0.290, 0.240), front(cloth_dk, cloth, cloth_dk)),
               ((0, -0.16, 0), (0.255, 0.205), front(cloth, rgb('f0a048'), cloth_dk)),
               ((0, -0.02, 0), (0.212, 0.162), front(cloth, cloth_hi, cloth))], n=8, cap1=False)
    hips.loft([((0, -0.02, 0), (0.160, 0.120), leather_dk),                    # pelvis under the skirts
               ((0, -0.20, 0), (0.150, 0.115), leather_dk)], n=6, cap0=True, cap1=False)

    head = Mesh('cloth')
    head.loft([((0, -0.04, -0.01), (0.215, 0.185), cloth_dk),                  # cowl over the shoulders
               ((0, 0.02, 0.0), (0.150, 0.140), cloth),
               ((0, 0.08, 0.0), (0.185, 0.185), front(cloth, void)),
               ((0, 0.19, 0.005), (0.215, 0.225), front(rgb('e8603a'), void)),
               ((0, 0.29, -0.010), (0.185, 0.205), front(cloth_hi, mix(void, cloth, 0.5))),
               ((0, 0.36, -0.045), (0.110, 0.130), cloth),
               ((0, 0.42, -0.110), (0.0, 0.0), cloth_dk)], n=8, cap1=False)

    visor = Mesh(emissive=True)                                                # coals that burn in the hood
    for sx in (-1, 1):                                                         # slanted slits laid on the cowl
        slit = [(sx * 0.016, 0.122, 0.224), (sx * 0.134, 0.146, 0.186),
                (sx * 0.134, 0.214, 0.208), (sx * 0.016, 0.180, 0.246)]
        visor.poly(slit if sx > 0 else slit[::-1], coal)

    def arm():
        m = Mesh('cloth')
        m.limb(0.28, 0.092, 0.075, cloth, cloth_dk, n=6)
        return m

    def forearm():
        m = Mesh('metal')
        m.limb(0.25, 0.072, 0.086, steel_dk, steel, n=6)
        m.loft([((0, -0.08, 0), (0.094, 0.094), steel_hi),                     # vambrace cuff
                ((0, -0.03, 0), (0.084, 0.084), gold)], n=6, cap1=False)
        m.ellipsoid((0, -0.315, 0.005), (0.068, 0.075, 0.078), leather, leather_dk, n=6, m=3)
        return m

    sword = Mesh('metal')
    sword.loft([((0, -0.13, 0), (0.024, 0.024), leather_dk),
                ((0, 0.10, 0), (0.024, 0.024), leather)], n=5, cap0=True)
    sword.octa((0, -0.165, 0), (0.045, 0.05, 0.045), gold)
    sword.box((-0.17, 0.095, -0.035), (0.17, 0.145, 0.035), gold)
    for sx in (-1, 1):
        sword.spike((sx * 0.17, 0.12, 0), 0.10, 0.035, gold, rz=-sx * 70, n=4)

    blade = Mesh(emissive=True, crease=30)
    edge, ridge, root, tip = rgb('ff5a10'), rgb('ffe9a0'), rgb('b02c08'), rgb('fff8dc')

    def blade_col(lo, hi):
        return lambda i: hi if i % 2 == 0 else lo
    blade.loft([((0, 0.0, 0), (0.085, 0.026), blade_col(root, edge)),
                ((0, 0.14, 0), (0.098, 0.028), blade_col(edge, ridge)),
                ((0, 0.92, 0), (0.074, 0.022), blade_col(edge, ridge)),
                ((0, 1.20, 0), (0.0, 0.0), tip)], n=4, phase=math.pi / 2, cap0=True, cap1=False, smooth=False)

    def thigh():
        m = Mesh('leather')
        m.limb(0.36, 0.108, 0.088, leather, leather_dk, n=6)
        return m

    def shin():
        m = Mesh('metal')
        m.limb(0.36, 0.090, 0.072, steel, steel_dk, n=6)
        m.dome((0, -0.04, 0.045), (0.070, 0.085, 0.060), steel_hi, steel, n=5, steps=2)       # knee cop
        m.ellipsoid((0, -0.415, 0.055), (0.082, 0.062, 0.155), leather, leather_dk, n=6, m=3)  # boot
        return m

    cape = Mesh('cloth', crease=80)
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
            ember = rgb('f08a2c')
            def outer(t):
                c = mix(cloth_hi, cloth, min(1.0, t * 1.25))
                return mix(c, ember, max(0.0, (t - 0.8) / 0.2) * 0.85)       # ember trim at the hem
            o0, o1 = outer(t0), outer(t1)
            n0, n1 = scale_col(o0, 0.62), scale_col(o1, 0.62)
            cape.poly([b, a, d, c], o0, cols=[o0, o0, o1, o1])                 # outer face (-Z)
            cape.poly([a, b, c, d], n0, cols=[n0, n0, n1, n1])                 # lining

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
# Brine Husk: a drowned pilgrim, bloated and salt-bleached, that lurches up
# out of the flooded floor. Pale cold flesh so it reads against warm stone.
# ---------------------------------------------------------------------------
def build_husk():
    flesh, flesh_dk, flesh_hi = rgb('a8c4a8'), rgb('5c7e6e'), rgb('d6ead0')
    rust = rgb('4f9478')                                                  # verdigris
    rag, rag_dk = rgb('1c2620'), rgb('111814')
    bone, kelp, glow = rgb('e6e2cc'), rgb('24402c'), rgb('c8fff0')
    void = rgb('0b1210')

    body = Mesh('flesh')
    body.loft([((0, -0.10, 0.0), (0.170, 0.130), flesh_dk),
               ((0, 0.10, 0.01), (0.150, 0.120), front(flesh, flesh_dk)),
               ((0, 0.32, 0.05), (0.215, 0.165), front(flesh, flesh_hi)),
               ((0, 0.46, 0.10), (0.200, 0.150), flesh_hi),
               ((0, 0.54, 0.13), (0.075, 0.075), flesh)], n=6, cap0=True)
    body.loft([((0, -0.34, 0.0), (0.215, 0.175), rag_dk),                      # ragged wrap
               ((0, -0.04, 0.0), (0.180, 0.140), rag)], n=6, cap1=False)
    body.loft([((0, 0.47, 0.115), (0.105, 0.105), rust),                       # iron collar, gone green
               ((0, 0.53, 0.130), (0.100, 0.100), scale_col(rust, 0.6))], n=6, cap1=False)
    body.dome((-0.17, 0.40, 0.02), (0.090, 0.085, 0.090), bone, flesh_dk, n=5, steps=2)   # barnacles
    body.dome((0.10, 0.36, -0.09), (0.075, 0.075, 0.075), bone, flesh_dk, n=5, steps=2)
    for dx in (-0.07, 0.0, 0.08):                                              # kelp down the back
        body.quad((dx - 0.035, 0.44, -0.07), (dx + 0.035, 0.44, -0.07),
                  (dx + 0.02, -0.05, -0.19), (dx - 0.02, -0.05, -0.19), kelp)

    head = Mesh('flesh')
    head.ellipsoid((0, 0.125, 0.02), (0.140, 0.160, 0.160), flesh_hi, flesh, n=6, m=4)
    head.ellipsoid((0, -0.02, 0.075), (0.085, 0.055, 0.085), flesh_dk, void, n=5, m=2)    # slack jaw
    for sx in (-1, 1):
        head.box((sx * 0.058 - 0.040, 0.085, 0.112), (sx * 0.058 + 0.040, 0.160, 0.150), void, skip='z')
        head.box((sx * 0.058 - 0.022, 0.100, 0.150), (sx * 0.058 + 0.022, 0.145, 0.160), glow, skip='z')

    def arm(sx):
        m = Mesh('flesh')
        m.limb(0.30, 0.068, 0.052, flesh, flesh_dk, n=4, phase=math.pi / 4)
        lower = Mesh()
        lower.limb(0.30, 0.052, 0.046, flesh_dk, flesh, n=4, phase=math.pi / 4)
        for k in (-1, 0, 1):                                                   # claws
            lower.spike((k * 0.03, -0.32, 0.0), 0.11, 0.018, bone, rx=180 + k * 4, rz=k * 16, n=3)
        m.add(lower.rot_x(-55).move(0, -0.30, 0))
        return m

    def thigh():
        m = Mesh('cloth')
        m.limb(0.36, 0.088, 0.070, rag, flesh_dk, n=4, phase=math.pi / 4)     # skin shows at the knee
        return m

    def shin():
        m = Mesh('flesh')
        m.limb(0.36, 0.062, 0.050, flesh_dk, flesh, n=4, phase=math.pi / 4)
        m.ellipsoid((0, -0.395, 0.05), (0.062, 0.045, 0.125), flesh, flesh_dk, n=5, m=2)
        return m

    rig('HUSK', [
        ('BODY', body, None, (0, 0.82, 0)),
        ('HEAD', head, 'BODY', (0, 0.55, 0.14)),
        ('ARM_L', arm(-1), 'BODY', (-0.225, 0.43, 0.09)),
        ('ARM_R', arm(1), 'BODY', (0.225, 0.43, 0.09)),
        ('LEG_L', thigh(), None, (-0.10, 0.80, 0)),
        ('SHIN_L', shin(), 'LEG_L', (0, -0.36, 0)),
        ('LEG_R', thigh(), None, (0.10, 0.80, 0)),
        ('SHIN_R', shin(), 'LEG_R', (0, -0.36, 0)),
    ], height=1.6)


# ---------------------------------------------------------------------------
# Salt Spitter: a tide-pool horror under a ridged violet shell. Its throat
# sac swells and glows before it spits, which is the player's cue to move.
# ---------------------------------------------------------------------------
def build_spitter():
    shell, shell_dk, shell_hi = rgb('7a4fa0'), rgb('2e1c48'), rgb('b58ad6')
    belly, spine = rgb('d9c9a8'), rgb('f2ead2')
    mouth, eye, pupil = rgb('2a0a18'), rgb('ffe65a'), rgb('201008')
    sac_lo, sac_hi = rgb('58d818'), rgb('eaff9a')
    under, under_mid = rgb('3a2448'), rgb('6a4e6c')     # on its back it must not look like a dish

    def plates(lo, hi):
        return lambda i: hi if i % 2 == 0 else lo

    body = Mesh('scale')
    body.loft([((0, -0.24, 0.02), (0.0, 0.0), under),
               ((0, -0.20, 0.02), (0.30, 0.36), under_mid),
               ((0, -0.06, 0.0), (0.44, 0.50), plates(shell_dk, shell)),
               ((0, 0.10, -0.02), (0.42, 0.49), plates(shell, shell_hi)),
               ((0, 0.24, -0.05), (0.28, 0.36), plates(shell, shell_hi)),
               ((0, 0.31, -0.08), (0.0, 0.0), shell_hi)], n=10, cap1=False, uwrap=3)
    for z, h in ((0.16, 0.20), (-0.06, 0.26), (-0.28, 0.20), (-0.44, 0.13)):   # dorsal spines
        y = 0.30 - 0.5 * (z + 0.08) ** 2
        body.spike((0, y - 0.03, z), h, 0.065, shell_dk, spine, rx=-22, n=4)
    for sx in (-1, 1):
        body.spike((sx * 0.30, 0.16, -0.20), 0.18, 0.055, shell_dk, spine, rz=-sx * 40, rx=-20, n=4)
        body.loft([((sx * 0.16, 0.16, 0.30), (0.040, 0.040), shell_dk),        # eye stalks
                   ((sx * 0.21, 0.36, 0.36), (0.032, 0.032), shell)], n=4, cap1=False)
        body.ellipsoid((sx * 0.21, 0.41, 0.36), (0.085, 0.085, 0.085), eye, rgb('c88a10'), n=6, m=3)
        body.box((sx * 0.21 - 0.03, 0.385, 0.43), (sx * 0.21 + 0.03, 0.435, 0.452), pupil, skip='z')

    def leg(sx, sz):
        m = Mesh('scale')
        m.limb(0.24, 0.080, 0.060, shell, shell_dk, n=4)
        lower = Mesh()
        lower.limb(0.30, 0.060, 0.022, shell_dk, spine, n=4)
        m.add(lower.rot_z(sx * 70).move(0, -0.24, 0))
        return m.rot_z(-sx * 78).rot_y(sz * sx * 28)

    snout = Mesh('scale')
    s = Mesh('scale')
    s.loft([((0, 0.0, 0), (0.200, 0.150), shell),
            ((0, 0.13, 0), (0.150, 0.115), shell_dk),
            ((0, 0.22, 0), (0.190, 0.150), belly),
            ((0, 0.19, 0), (0.125, 0.095), mouth)], n=8, cap1=True)
    snout.add(s.rot_x(90))
    for sx in (-1, 1):                                                         # mandibles
        snout.spike((sx * 0.15, -0.05, 0.16), 0.20, 0.04, spine, rx=78, rz=sx * 14, n=3)

    sac = Mesh(emissive=True)
    sac.ellipsoid((0, 0, 0), (0.17, 0.15, 0.17), sac_hi, sac_lo, n=6, m=3)

    rig('SPIT', [
        ('BODY', body, None, (0, 0.50, 0)),
        ('SNOUT', snout, 'BODY', (0, -0.02, 0.42)),
        ('SAC', sac, 'BODY', (0, -0.19, 0.34)),
        ('LEG_FL', leg(-1, 1), 'BODY', (-0.33, -0.12, 0.24)),
        ('LEG_FR', leg(1, 1), 'BODY', (0.33, -0.12, 0.24)),
        ('LEG_BL', leg(-1, -1), 'BODY', (-0.35, -0.12, -0.22)),
        ('LEG_BR', leg(1, -1), 'BODY', (0.35, -0.12, -0.22)),
    ], height=1.0, floor_shade=0.7)


# ---------------------------------------------------------------------------
# Tidebound Brute: a drowned giant armoured in coral and shell, all shoulders
# and fists. Slate hide, bone-white growths, cold lantern eyes.
# ---------------------------------------------------------------------------
def build_brute():
    hide, hide_dk, hide_hi = rgb('5f8f8a'), rgb('2c464a'), rgb('8cc0b2')
    belly, coral, coral_hi = rgb('14242c'), rgb('b8f0e0'), rgb('ecfff6')   # cold sea-growths
    bone, iron, glow = rgb('e9e3cb'), rgb('3a3f47'), rgb('7ffff0')
    void = rgb('0a1014')

    torso = Mesh('scale')
    torso.loft([((0, -0.26, 0.0), (0.380, 0.300), hide_dk),
                ((0, 0.00, 0.02), (0.450, 0.370), front(hide, belly, hide_dk)),
                ((0, 0.34, 0.04), (0.570, 0.410), front(hide, belly, hide_dk)),
                ((0, 0.58, 0.07), (0.540, 0.370), front(hide_hi, hide_hi, hide)),
                ((0, 0.70, 0.12), (0.220, 0.200), hide)], n=8, cap0=True)
    torso.loft([((0, -0.30, 0.0), (0.410, 0.330), iron),                       # rusted girdle
                ((0, -0.14, 0.01), (0.445, 0.365), scale_col(iron, 1.5))], n=8, cap1=False)
    for sx in (-1, 1):
        torso.dome((sx * 0.47, 0.52, 0.02), (0.24, 0.20, 0.25), coral, hide_dk, n=6, steps=2)
        torso.spike((sx * 0.52, 0.66, 0.02), 0.34, 0.075, coral, coral_hi, rz=-sx * 28, n=4)
        torso.spike((sx * 0.40, 0.68, -0.14), 0.26, 0.065, coral, coral_hi, rz=-sx * 12, rx=-24, n=4)
        torso.spike((sx * 0.62, 0.56, 0.05), 0.22, 0.060, coral, coral_hi, rz=-sx * 62, n=4)
    for z, y, h in ((-0.30, 0.46, 0.22), (-0.34, 0.22, 0.18), (-0.30, 0.0, 0.13)):   # spine ridge
        torso.spike((0, y, z), h, 0.07, hide_dk, bone, rx=-62, n=4)

    head = Mesh('scale')
    head.ellipsoid((0, 0.12, 0.03), (0.175, 0.175, 0.200), hide_hi, hide, n=6, m=4)
    head.ellipsoid((0, 0.015, 0.10), (0.165, 0.085, 0.150), hide, hide_dk, n=6, m=2)       # jaw
    for sx in (-1, 1):
        head.spike((sx * 0.085, 0.04, 0.215), 0.13, 0.03, bone, rx=8, rz=-sx * 6, n=3)     # tusks
        head.spike((sx * 0.14, 0.20, -0.02), 0.26, 0.055, bone, rz=-sx * 58, rx=-10, n=4)  # horns
        head.box((sx * 0.078 - 0.046, 0.110, 0.170), (sx * 0.078 + 0.046, 0.175, 0.212), void, skip='z')
        head.box((sx * 0.078 - 0.028, 0.124, 0.212), (sx * 0.078 + 0.028, 0.162, 0.222), glow, skip='z')

    def inner(m, sx):                                                          # dark inside, so the arm parts from the chest
        return m.tint(lambda p, c: belly if p[0] * sx < -0.06 else c)

    def arm(sx):
        m = Mesh('scale')
        m.limb(0.42, 0.175, 0.150, hide, hide_dk, n=6, bulge=1.12)
        return inner(m, sx)

    def forearm(sx):
        m = Mesh('scale')
        m.limb(0.42, 0.150, 0.190, hide_dk, hide, n=6, bulge=1.05)
        inner(m, sx)
        m.ellipsoid((0, -0.52, 0.02), (0.205, 0.190, 0.215), hide_hi, hide_dk, n=6, m=3)   # fist
        for k in (-1, 0, 1):                                                   # coral knuckles
            m.spike((k * 0.10, -0.60, 0.16), 0.14, 0.05, coral, coral_hi, rx=118, rz=k * 12, n=3)
        m.dome((sx * 0.13, -0.26, 0.0), (0.10, 0.10, 0.12), coral, hide_dk, n=5, steps=1)
        return m

    def leg():
        m = Mesh('scale')
        m.limb(0.34, 0.195, 0.155, hide, hide_dk, n=6)
        lower = Mesh()
        lower.limb(0.30, 0.150, 0.130, hide_dk, hide_dk, n=6)
        lower.ellipsoid((0, -0.335, 0.07), (0.165, 0.095, 0.235), hide, hide_dk, n=6, m=2)
        m.add(lower.move(0, -0.34, 0))
        return m

    rig('BRUTE', [
        ('TORSO', torso, None, (0, 1.02, 0)),
        ('HEAD', head, 'TORSO', (0, 0.68, 0.16)),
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
    robe, robe_dk, robe_hi = rgb('107c78'), rgb('09484e'), rgb('1fa08e')     # drowned teal
    hem, hem_dk = rgb('0a2628'), rgb('061a1c')                                # waterlogged, near black
    pall, pall_dk = rgb('34264a'), rgb('1c1430')                              # violet-black mantle
    salt, gilt, verd = rgb('8fcab2'), rgb('d8a23c'), rgb('78c4a0')            # one gold accent on the teal
    bone, bone_dk, glow = rgb('d8d8bc'), rgb('5f7866'), rgb('c8fff0')
    void, wood = rgb('05090a'), rgb('2c4a44')

    def folds(col, face=None):                                                # light ridge, dark trough
        return lambda i: face if (face and i == 0) else (robe_dk if i % 2 else col)

    lower = Mesh('cloth')
    lower.loft([((0, 0.10, 0.0), (0.640, 0.640), front(hem, gilt, hem_dk)),    # the stole runs down the front
                ((0, 0.22, 0.0), (0.580, 0.580), lambda i: gilt if i == 0 else (hem_dk if i % 2 else hem)),
                ((0, 0.62, 0.0), (0.450, 0.430), folds(robe, gilt)),
                ((0, 1.05, 0.0), (0.330, 0.290), folds(robe_hi, gilt)),
                ((0, 1.36, 0.0), (0.265, 0.215), front(robe, gilt, robe))], n=10, cap1=False, uwrap=4)
    lower._map(lambda p: (p[0], p[1] + (0.11 if p[1] < 0.15 and
                                        math.sin(5 * math.atan2(p[0], p[2])) > 0.2 else 0.0), p[2]))

    def narrow(p):                                    # pull the two seams beside the front in: a stole, not a slab
        a, r = math.atan2(p[0], p[2]), math.hypot(p[0], p[2])
        if abs(abs(a) - math.pi / 5) < 0.01:
            a *= 0.55
        return (r * math.sin(a), p[1], r * math.cos(a))
    lower._map(narrow)
    lower.loft([((0, 0.30, 0), (0.50, 0.50), void),                            # darkness under the hem
                ((0, 0.34, 0), (0.0, 0.0), void)], n=10, cap1=False)

    torso = Mesh('cloth')
    torso.loft([((0, -0.02, 0.0), (0.255, 0.205), front(robe_dk, gilt)),
                ((0, 0.28, 0.02), (0.330, 0.235), front(robe, gilt)),
                ((0, 0.47, 0.02), (0.350, 0.235), front(pall, gilt)),
                ((0, 0.58, 0.02), (0.130, 0.115), pall_dk)], n=8)
    torso.loft([((0, 0.36, 0.01), (0.520, 0.300), front(pall, gilt)),                  # mantle
                ((0, 0.50, 0.01), (0.400, 0.260), front(pall, gilt)),
                ((0, 0.60, 0.01), (0.170, 0.150), pall_dk)], n=8, cap1=False)
    for sx in (-1, 1):
        torso.spike((sx * 0.44, 0.46, 0.0), 0.30, 0.07, pall, salt, rz=-sx * 38, n=4)
        torso.spike((sx * 0.33, 0.52, -0.10), 0.22, 0.055, pall, salt, rz=-sx * 14, rx=-20, n=4)

    head = Mesh('bone')
    head.ellipsoid((0, 0.14, 0.02), (0.170, 0.185, 0.190), bone, bone_dk, n=8, m=4)
    head.ellipsoid((0, -0.01, 0.08), (0.095, 0.070, 0.095), bone_dk, void, n=5, m=2)       # jaw
    head.tint(lambda p, c: void if p[2] > 0.06 else c)                         # the face is a black recess
    head.loft([((0, 0.20, 0.0), (0.175, 0.165), gilt),                         # mitre, gold banded
               ((0, 0.27, 0.0), (0.185, 0.150), front(robe, gilt)),
               ((0, 0.52, 0.0), (0.150, 0.085), front(robe_hi, gilt)),
               ((0, 0.74, 0.0), (0.0, 0.0), gilt)], n=8, cap1=False)
    for sx in (-1, 1):
        head.box((sx * 0.068 - 0.046, 0.095, 0.150), (sx * 0.068 + 0.046, 0.170, 0.196), void, skip='z')

    eyes = Mesh(emissive=True)                                                 # corpse-light in the sockets
    for sx in (-1, 1):
        eyes.box((sx * 0.072 - 0.038, 0.106, 0.200), (sx * 0.072 + 0.038, 0.158, 0.224), glow, skip='zXxYy')   # front face only

    # The crozier arm is brighter than its twin and its hand thicker, so the
    # staff reads as held and not as a pole standing beside him.
    ivory = rgb('f4f2d6')

    def arm(col=pall, col_dk=robe_dk, cuff=robe_hi):
        m = Mesh('cloth')
        m.limb(0.44, 0.105, 0.130, col, col_dk, n=6)
        m.loft([((0, -0.62, -0.03), (0.175, 0.175), cuff),                      # hanging sleeve
                ((0, -0.40, 0.0), (0.135, 0.135), col_dk)], n=6, cap1=False)
        return m

    def forearm(thick=1.0, col=bone, col_dk=bone_dk, reach=0.0):
        m = Mesh('bone')
        m.limb(0.40, 0.046 * thick, 0.038 * thick, col_dk, col, n=4)
        m.ellipsoid((0, -0.445, 0.0), (0.055 * thick, 0.065 * thick, 0.060 * thick), col, col_dk, n=5, m=2)
        for k in (-1, 0, 1):
            m.spike((k * 0.03 * thick, -0.49, 0.01), 0.13, 0.016 * thick, col, rx=172, rz=k * 14, n=3)
        return m.rot_z(-reach)                                                 # bent in toward the body

    staff = Mesh('wood')
    staff.loft([((0, -1.05, 0), (0.0, 0.0), wood),
                ((0, -0.95, 0), (0.032, 0.032), wood),
                ((0, 1.30, 0), (0.030, 0.030), scale_col(wood, 1.3)),
                ((0, 1.36, 0), (0.075, 0.075), verd),
                ((0, 1.44, 0), (0.035, 0.035), verd)], n=5)
    staff.loft([((0, 0.06, 0), (0.0, 0.0), gilt),                              # gold collar above the grip
                ((0, 0.14, 0), (0.080, 0.080), gilt),
                ((0, 0.24, 0), (0.0, 0.0), gilt)], n=4, cap1=False)
    staff.box((-0.30, 1.42, -0.035), (0.30, 1.49, 0.035), verd)
    for x, h in ((-0.27, 0.42), (0.0, 0.62), (0.27, 0.42)):                    # trident tines
        staff.spike((x, 1.47, 0), h, 0.045, verd, salt, n=4)

    orb = Mesh(emissive=True)                                                  # the corpse-light it carries
    orb.ellipsoid((0, 0, 0), (0.11, 0.13, 0.11), rgb('eafff8'), rgb('30d8b8'), n=6, m=3)

    rig('PRIOR', [
        ('ROBE', lower, None, (0, 0, 0)),
        ('TORSO', torso, 'ROBE', (0, 1.34, 0)),
        ('HEAD', head, 'TORSO', (0, 0.62, 0.03)),
        ('EYES', eyes, 'HEAD', (0, 0, 0)),
        ('ARM_L', arm(), 'TORSO', (-0.41, 0.47, 0)),
        ('FOREARM_L', forearm(), 'ARM_L', (0, -0.44, 0)),
        ('ARM_R', arm(pall, robe_hi, salt), 'TORSO', (0.37, 0.47, 0)),
        ('FOREARM_R', forearm(1.5, ivory, salt, reach=22), 'ARM_R', (0, -0.44, 0)),
        ('STAFF', staff, 'FOREARM_R', (-0.167, -0.413, 0.0)),                  # in the middle of the hand
        ('ORB', orb, 'STAFF', (0, 1.72, 0.10)),
    ], height=2.9, floor_shade=0.72)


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

    def sector(half, segs, reach):
        """Melee warning pointing +Z, `half` degrees each way: only an outline.
        A rim just inside the reach with a clear feather past it, and a lit line
        down both sides. `reach` (metres) sets the width of the side lines and
        keeps the band of the long cleave from growing with it."""
        inner = max(0.76, 1.0 - 0.8 / reach)
        mesh = bands(Mesh(emissive=True), [(inner, 0), (0.955, 255), (1.0, 0)], n=segs,
                     a0=math.radians(-half), a1=math.radians(half))
        for s in (-1, 1):
            a = math.radians(s * half)

            def pt(r, inset):                     # `inset` metres in from the side
                off = -s * inset / reach
                return (math.sin(a) * r + math.cos(a) * off, 0.0, math.cos(a) * r - math.sin(a) * off)
            for (x0, k0), (x1, k1) in (((0.0, 0), (0.09, 1)), ((0.09, 1), (0.24, 0))):
                mesh.poly([pt(0.14, x0), pt(0.95, x0), pt(0.95, x1), pt(0.14, x1)], W,
                          alphas=[60 * k0, 230 * k0, 230 * k1, 60 * k1])
        return mesh

    def rim(half, segs):
        """The long cleave's warning: a thin arc alone, with no side lines."""
        return bands(Mesh(emissive=True), [(0.94, 0), (0.972, 255), (1.0, 0)], n=segs,
                     a0=math.radians(-half), a1=math.radians(half))

    # The three melee arcs, matching the cosines the rules test against.
    for name, half, segs, reach in (('', 55, 6, 2.9), ('_BRUTE', 65, 7, 3.1),     # husk strike, brute swipe
                                    ('_CLEAVE', 80, 10, 5.15)):                   # the Prior's cleave
        cleave = name == '_CLEAVE'
        reg('CONE' + name, rim(half, 2 * segs) if cleave else sector(half, segs, reach))
        reg('CONE_FILL' + name, front_fill(Mesh(emissive=True), segs, math.radians(-half), math.radians(half),
                                           0.4 if cleave else 0.0))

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

    # Sword slash: a crescent covering 150 degrees. White-hot just inside its
    # outer edge, trailing to ember on the inside, brightest toward the leading end.
    slash = Mesh(emissive=True)
    seg = 8
    ember, body = (255, 120, 50), (255, 215, 160)

    def cross(t):
        a = math.radians(-75 + 150 * t)
        w = math.sin(math.pi * t ** 2.2) * (0.3 + 0.7 * t)        # bright at the leading end only
        r_in = 1 - 0.50 * math.sin(math.pi * t)
        out = []
        for r, col, al in ((r_in, ember, 0), (1 - (1 - r_in) * 0.24, W, int(255 * w)), (1.04, body, 0)):
            out.append(((math.sin(a) * r, 0, math.cos(a) * r), col, al))
        return out

    for i in range(seg):
        c0, c1 = cross(i / seg), cross((i + 1) / seg)
        for k in range(2):
            quad = [c0[k], c0[k + 1], c1[k + 1], c1[k]]
            slash.poly([q[0] for q in quad], W, cols=[q[1] for q in quad], alphas=[q[2] for q in quad])
    reg('SLASH', slash)

    # An enemy's blow: the same crescent, thinner (less to blend at a cleave's
    # reach) and white, so that the tint alone colours it.
    foe = Mesh(emissive=True)

    def foe_cross(t):
        a = math.radians(-75 + 150 * t)
        w = math.sin(math.pi * t ** 1.5)
        r_in = 1 - 0.30 * math.sin(math.pi * t)
        return [((math.sin(a) * r, 0, math.cos(a) * r), al)
                for r, al in ((r_in, 0), (1 - (1 - r_in) * 0.22, int(255 * w)), (1.04, 0))]

    for i in range(seg):
        c0, c1 = foe_cross(i / seg), foe_cross((i + 1) / seg)
        for k in range(2):
            quad = [c0[k], c0[k + 1], c1[k + 1], c1[k]]
            foe.poly([q[0] for q in quad], W, alphas=[q[1] for q in quad])
    reg('SLASH_FOE', foe)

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
    # Charge lane: two thin edge lines and nothing between them but the growing fill.
    lane('STRIP', [[(-0.5, 0, W), (-0.46, 255, W), (-0.40, 255, W), (-0.36, 0, W)],
                   [(0.36, 0, W), (0.40, 255, W), (0.46, 255, W), (0.5, 0, W)]], both_ends)
    # Aim line: a bright core with soft, redder sides.
    side = (255, 120, 90)
    lane('LINE', [[(-0.5, 0, side), (0.0, 255, W), (0.5, 0, side)]], both_ends)
    # The part that grows with a wind-up: the rails' cross-section filled in,
    # brightest at its advancing front.
    lane('FILL', [[(-0.5, 0, W), (-0.40, 255, W), (0.40, 255, W), (0.5, 0, W)]], [(0.0, 0.0), (0.85, 1.0), (1.0, 0.0)])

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
