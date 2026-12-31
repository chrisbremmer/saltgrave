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
    flesh, flesh_dk, flesh_hi = rgb('86b3a4'), rgb('3a5c5a'), rgb('cfe6d2')
    rust = rgb('4f9478')                                                  # verdigris
    rag, rag_dk = rgb('3d4a38'), rgb('1f2a22')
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
        m.limb(0.36, 0.088, 0.070, rag, rag_dk, n=4, phase=math.pi / 4)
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

    def plates(lo, hi):
        return lambda i: hi if i % 2 == 0 else lo

    body = Mesh('scale')
    body.loft([((0, -0.24, 0.02), (0.0, 0.0), belly),
               ((0, -0.20, 0.02), (0.30, 0.36), belly),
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
    hide, hide_dk, hide_hi = rgb('4d6a7c'), rgb('22323e'), rgb('7fa3b4')
    belly, coral, coral_hi = rgb('9fb7a8'), rgb('4e9c8a'), rgb('d4ecdc')   # cold sea-growths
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

    def arm():
        m = Mesh('scale')
        m.limb(0.42, 0.175, 0.150, hide, hide_dk, n=6, bulge=1.12)
        return m

    def forearm(sx):
        m = Mesh('scale')
        m.limb(0.42, 0.150, 0.190, hide_dk, hide, n=6, bulge=1.05)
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
        ('ARM_L', arm(), 'TORSO', (-0.62, 0.50, 0.04)),
        ('FOREARM_L', forearm(-1), 'ARM_L', (0, -0.42, 0)),
        ('ARM_R', arm(), 'TORSO', (0.62, 0.50, 0.04)),
        ('FOREARM_R', forearm(1), 'ARM_R', (0, -0.42, 0)),
        ('LEG_L', leg(), None, (-0.25, 0.80, 0)),
        ('LEG_R', leg(), None, (0.25, 0.80, 0)),
    ], height=2.1)


# ---------------------------------------------------------------------------
# The Drowned Prior: the abbot who rang the bell as the sea came in. He hangs
# above the floor in salt-stiff vestments, mitred, with a trident crozier.
# ---------------------------------------------------------------------------
def build_prior():
    robe, robe_dk, robe_hi = rgb('12918a'), rgb('09484e'), rgb('2cc4ac')     # drowned teal
    salt, stole, gilt = rgb('8fcab2'), rgb('4fae8c'), rgb('78c4a0')           # verdigris, never gold
    bone, bone_dk, glow = rgb('d8d8bc'), rgb('5f7866'), rgb('7ffff0')
    void, wood = rgb('06090c'), rgb('24342e')

    def folds(col, face=None):                                                # light ridge, dark trough
        return lambda i: face if (face and i == 0) else (robe_dk if i % 2 else col)

    lower = Mesh('cloth')
    lower.loft([((0, 0.10, 0.0), (0.640, 0.640), front(salt, salt, stole)),    # tide-stained hem
                ((0, 0.22, 0.0), (0.580, 0.580), folds(robe_dk, stole)),
                ((0, 0.62, 0.0), (0.450, 0.430), folds(robe, stole)),
                ((0, 1.05, 0.0), (0.330, 0.290), folds(robe_hi, salt)),
                ((0, 1.36, 0.0), (0.265, 0.215), front(robe, salt, robe))], n=10, cap1=False, uwrap=4)
    lower._map(lambda p: (p[0], p[1] + (0.11 if p[1] < 0.15 and
                                        math.sin(5 * math.atan2(p[0], p[2])) > 0.2 else 0.0), p[2]))
    lower.loft([((0, 0.30, 0), (0.50, 0.50), void),                            # darkness under the hem
                ((0, 0.34, 0), (0.0, 0.0), void)], n=10, cap1=False)

    torso = Mesh('cloth')
    torso.loft([((0, -0.02, 0.0), (0.255, 0.205), front(robe_dk, bone_dk)),
                ((0, 0.28, 0.02), (0.330, 0.235), front(robe, bone)),
                ((0, 0.47, 0.02), (0.350, 0.235), front(robe_hi, bone)),
                ((0, 0.58, 0.02), (0.130, 0.115), bone_dk)], n=8)
    torso.loft([((0, 0.36, 0.01), (0.520, 0.300), front(salt, salt, stole)),           # mantle, pale edged
                ((0, 0.50, 0.01), (0.400, 0.260), front(stole, salt)),
                ((0, 0.60, 0.01), (0.170, 0.150), bone_dk)], n=8, cap1=False)
    for sx in (-1, 1):
        torso.spike((sx * 0.44, 0.46, 0.0), 0.30, 0.07, salt, bone, rz=-sx * 38, n=4)
        torso.spike((sx * 0.33, 0.52, -0.10), 0.22, 0.055, salt, bone, rz=-sx * 14, rx=-20, n=4)

    head = Mesh('bone')
    head.ellipsoid((0, 0.14, 0.02), (0.170, 0.185, 0.190), bone, bone_dk, n=8, m=4)
    head.ellipsoid((0, -0.01, 0.08), (0.095, 0.070, 0.095), bone_dk, void, n=5, m=2)       # jaw
    head.loft([((0, 0.20, 0.0), (0.175, 0.165), salt),                         # mitre
               ((0, 0.27, 0.0), (0.185, 0.150), front(robe, bone)),
               ((0, 0.52, 0.0), (0.150, 0.085), front(robe_hi, bone)),
               ((0, 0.74, 0.0), (0.0, 0.0), bone)], n=8, cap1=False)
    for sx in (-1, 1):
        head.box((sx * 0.068 - 0.046, 0.095, 0.150), (sx * 0.068 + 0.046, 0.170, 0.196), void, skip='z')

    eyes = Mesh(emissive=True)                                                 # corpse-light in the sockets
    for sx in (-1, 1):
        eyes.box((sx * 0.072 - 0.032, 0.108, 0.200), (sx * 0.072 + 0.032, 0.156, 0.224), glow, skip='zXxYy')   # front face only

    def arm():
        m = Mesh('cloth')
        m.limb(0.44, 0.105, 0.130, robe, robe_dk, n=6)
        m.loft([((0, -0.62, -0.03), (0.175, 0.175), stole),                     # hanging sleeve
                ((0, -0.40, 0.0), (0.135, 0.135), robe_dk)], n=6, cap1=False)
        return m

    def forearm():
        m = Mesh('bone')
        m.limb(0.40, 0.046, 0.038, bone_dk, bone, n=4)
        m.ellipsoid((0, -0.445, 0.0), (0.055, 0.065, 0.060), bone, bone_dk, n=5, m=2)
        for k in (-1, 0, 1):
            m.spike((k * 0.03, -0.49, 0.01), 0.13, 0.016, bone, rx=172, rz=k * 14, n=3)
        return m

    staff = Mesh('wood')
    staff.loft([((0, -1.05, 0), (0.0, 0.0), wood),
                ((0, -0.95, 0), (0.032, 0.032), wood),
                ((0, 1.30, 0), (0.030, 0.030), scale_col(wood, 1.5)),
                ((0, 1.36, 0), (0.075, 0.075), gilt),
                ((0, 1.44, 0), (0.035, 0.035), gilt)], n=5)
    staff.box((-0.30, 1.42, -0.035), (0.30, 1.49, 0.035), gilt)
    for x, h in ((-0.27, 0.42), (0.0, 0.62), (0.27, 0.42)):                    # trident tines
        staff.spike((x, 1.47, 0), h, 0.045, gilt, salt, n=4)
    for sx in (-1, 1):
        staff.spike((sx * 0.30, 1.455, 0), 0.12, 0.04, gilt, rz=-sx * 100, n=4)

    orb = Mesh(emissive=True)                                                  # the corpse-light it carries
    orb.ellipsoid((0, 0, 0), (0.11, 0.13, 0.11), rgb('eafff8'), rgb('30d8b8'), n=6, m=3)

    rig('PRIOR', [
        ('ROBE', lower, None, (0, 0, 0)),
        ('TORSO', torso, 'ROBE', (0, 1.34, 0)),
        ('HEAD', head, 'TORSO', (0, 0.62, 0.03)),
        ('EYES', eyes, 'HEAD', (0, 0, 0)),
        ('ARM_L', arm(), 'TORSO', (-0.41, 0.47, 0)),
        ('FOREARM_L', forearm(), 'ARM_L', (0, -0.44, 0)),
        ('ARM_R', arm(), 'TORSO', (0.41, 0.47, 0)),
        ('FOREARM_R', forearm(), 'ARM_R', (0, -0.44, 0)),
        ('STAFF', staff, 'FOREARM_R', (0, -0.46, 0.03)),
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

    # One 2 m portcullis section of rusted iron. The camera only ever sees its
    # +Z face (doors are turned 0 or 90 degrees), so backs are left out.
    gate = Mesh('metal', ao=0.6)
    bar_iron, rust, stud = rgb('4e4446'), rgb('87502e'), rgb('b8a284')
    for i in range(5):
        x = -0.8 + i * 0.4
        x0, x1, lo, hi = x - 0.065, x + 0.065, 0.22, 2.25
        gate.poly([(x0, lo, 0.06), (x1, lo, 0.06), (x1, hi, 0.06), (x0, hi, 0.06)], rust,
                  cols=[rust, rust, bar_iron, bar_iron])
        for ex, sx in ((x0, -1), (x1, 1)):
            gate.poly_out([(ex, lo, -0.06), (ex, lo, 0.06), (ex, hi, 0.06), (ex, hi, -0.06)],
                          (x, 1.0, 0.0), scale_col(bar_iron, 0.55))
        gate.prism(4, 0.02, 0.22, 0.0, 0.09, rust, c0=(x, 0), c1=(x, 0), caps='', phase=math.pi / 4)
    for y in (0.55, 1.35):
        gate.box((-1.0, y - 0.07, -0.08), (1.0, y + 0.07, 0.09), scale_col(bar_iron, 0.85),
                 top=rgb('7a6a62'), skip='zxX')
    gate.box((-1.0, 2.18, -0.11), (1.0, 2.42, 0.11), rgb('3a3234'), top=rgb('8c7c70'), skip='zxX')
    for y in (0.55, 1.35):
        for i in range(5):
            x = -0.8 + i * 0.4
            gate.quad((x, y - 0.065, 0.095), (x + 0.065, y, 0.095), (x, y + 0.065, 0.095),
                      (x - 0.065, y, 0.095), stud)
    reg('GATE', gate)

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
    orb = Mesh(emissive=True)
    orb.octa((0, 0, 0), (0.2, 0.24, 0.2), rgb('d81e2c'), top=rgb('ff7a80'))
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

    bolt = Mesh(emissive=True)
    bolt.octa((0, 0, 0), (0.27, 0.27, 0.27), rgb('30d8b8'), top=rgb('c8fff0'))
    bolt.octa((0, 0, 0), (0.12, 0.4, 0.12), rgb('e8fff8'))
    reg('BOLT', bolt)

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
    sarc.taper(0.0, 0.14, 1.06, 2.14, 1.00, 2.08, stone_dk)
    sarc.taper(0.14, 0.64, 0.86, 1.94, 0.94, 2.02, stone)
    sarc.taper(0.64, 0.76, 1.04, 2.12, 0.92, 2.00, stone_hi)
    sarc.ellipsoid((0, 0.80, -0.08), (0.24, 0.13, 0.66), stone_hi, stone, n=6, m=3)     # effigy
    sarc.ellipsoid((0, 0.86, 0.66), (0.15, 0.13, 0.16), stone_hi, stone, n=6, m=3)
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

    # Area warning: a faint field, a bright rim just inside and a soft edge.
    reg('DISC', bands(Mesh(emissive=True), [(0, 24), (0.70, 56), (0.92, 255), (1.0, 0)], n=20))

    soft = Mesh(emissive=True)                                                # opaque centre, clear rim
    for i in range(N):
        soft.poly([(0, 0, 0), ring_pt(i, 1), ring_pt(i + 1, 1)], W, alphas=[255, 0, 0])
    reg('DISC_SOFT', soft)

    # A line of light with soft edges on both sides.
    reg('RING', bands(Mesh(emissive=True), [(0.70, 0), (0.90, 255), (1.0, 0)], n=24))

    def sector(half, mid):
        """Melee warning pointing +Z, `half` degrees each way: the radial profile of
        DISC, a lit line down both sides and a soft angular edge. `mid` is the
        number of plain segments between the two sides."""
        inner = half - 12
        angs = ([-half, -half + 4] + [-inner + 2 * inner * i / mid for i in range(mid + 1)]
                + [half - 4, half])
        kind = [0, 2] + [1] * (mid + 1) + [2, 0]                  # edge, side line, field
        stops = [(0, 22, 22), (0.74, 50, 165), (0.93, 255, 255), (1.0, 0, 0)]
        mesh = Mesh(emissive=True)

        def vert(j, s):
            a, (r, field, side) = math.radians(angs[j]), stops[s]
            return (math.sin(a) * r, 0.0, math.cos(a) * r), (0, field, side)[kind[j]]

        for j in range(len(angs) - 1):
            for s in range(len(stops) - 1):
                quad = [vert(j, s), vert(j, s + 1), vert(j + 1, s + 1)]
                if stops[s][0] > 0:
                    quad.append(vert(j + 1, s))
                mesh.poly([p for p, _ in quad], W, alphas=[al for _, al in quad])
        return mesh

    # The three melee arcs, matching the cosines the rules test against.
    reg('CONE', sector(55, 3))           # husk strike
    reg('CONE_BRUTE', sector(65, 4))     # brute swipe
    reg('CONE_CLEAVE', sector(80, 5))    # the Prior's cleave

    # Sword slash: a crescent covering 150 degrees. White-hot just inside its
    # outer edge, trailing to ember on the inside, brightest toward the leading end.
    slash = Mesh(emissive=True)
    seg = 8
    ember, body = (255, 120, 50), (255, 215, 160)

    def cross(t):
        a = math.radians(-75 + 150 * t)
        w = math.sin(math.pi * t ** 1.6)                          # peak near t = 0.65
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

    # Floor strips: 1 wide, 1 long along +Z. `xs` is (x, alpha) across the strip
    # and `zs` (z, alpha) along it.
    def lane(name, xs, zs):
        strip = Mesh(emissive=True)
        for (x0, al0), (x1, al1) in zip(xs, xs[1:]):
            for (z0, k0), (z1, k1) in zip(zs, zs[1:]):
                strip.poly([(x0, 0, z0), (x0, 0, z1), (x1, 0, z1), (x1, 0, z0)], W,
                           alphas=[int(al0 * k0), int(al0 * k1), int(al1 * k1), int(al1 * k0)])
        reg(name, strip)

    far = [(0.0, 1.0), (0.75, 0.75), (1.0, 0.0)]                  # fades out at the far end
    # Charge lane: soft sides, a bright line inside each and a faint middle.
    lane('STRIP', [(-0.5, 0), (-0.40, 255), (-0.24, 70), (0.24, 70), (0.40, 255), (0.5, 0)], far)
    # Aim line: one soft-sided thread.
    lane('LINE', [(-0.5, 0), (0.0, 255), (0.5, 0)], far)
    # The part that grows with a wind-up: brightest at its advancing front.
    lane('FILL', [(-0.5, 0), (-0.34, 255), (0.34, 255), (0.5, 0)], [(0.0, 0.25), (0.90, 1.0), (1.0, 0.0)])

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
