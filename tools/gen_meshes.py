#!/usr/bin/env python3
"""Builds every 3D model in Saltgrave from code and writes them as C arrays.

Usage: gen_meshes.py OUT_DIR   ->  OUT_DIR/meshes.c, OUT_DIR/meshes.h

Characters are rigs of rigid parts (torso, head, limbs ...). Each part is
modelled around its joint, so the game can animate a character by rotating
parts about their pivots; there are no skinned meshes or animation files.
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


def rig(name, parts):
    """parts: [(PART, Mesh, parent, pivot)] -> registers meshes and the rig."""
    rows = []
    for part, mesh, parent, pivot in parts:
        rows.append((part, reg('%s_%s' % (name, part), mesh), parent, pivot))
    RIGS.append((name, rows))


# ---------------------------------------------------------------------------
# The Ashwarden: a hooded ember-knight. Crimson cloth, dark steel, a blade
# that burns from within.
# ---------------------------------------------------------------------------
def build_player():
    cloth, cloth_dk = rgb('8a2019'), rgb('5c1410')
    leather, steel = rgb('3a2a22'), rgb('9aa0aa')
    gold, ember, ember_hot = rgb('d0a444'), rgb('ff7a1e'), rgb('ffd070')
    shadow = rgb('140d0d')

    torso = Mesh()
    torso.taper(0.0, 0.62, 0.50, 0.32, 0.68, 0.40, cloth, front=mix(cloth, gold, 0.18))
    torso.box((-0.27, -0.06, -0.18), (0.27, 0.07, 0.18), leather)            # belt
    torso.box((-0.07, -0.05, 0.17), (0.07, 0.06, 0.21), gold)                 # buckle
    torso.taper(-0.46, 0.0, 0.66, 0.50, 0.50, 0.32, cloth_dk, caps='')        # skirts
    torso.box((-0.09, -0.50, 0.2), (0.09, 0.0, 0.27), gold, skip='yz')        # tabard strip
    for sx in (-1, 1):                                                        # pauldrons
        torso.taper(0.50, 0.70, 0.34, 0.40, 0.24, 0.30, steel, c0=(sx * 0.40, 0), c1=(sx * 0.43, 0))
    torso.box((-0.16, 0.60, -0.14), (0.16, 0.70, 0.14), cloth_dk)             # collar

    head = Mesh(ao=0.8)
    head.prism(6, 0.0, 0.30, 0.25, 0.23, cloth, caps='', phase=math.pi / 6)
    head.prism(6, 0.30, 0.52, 0.23, 0.03, cloth_dk, c1=(0, -0.12), phase=math.pi / 6)
    head.box((-0.14, 0.04, 0.17), (0.14, 0.27, 0.235), shadow, skip='z')       # face in shadow
    for sx in (-1, 1):                                                        # ember eyes
        head.box((sx * 0.09 - 0.035, 0.15, 0.23), (sx * 0.09 + 0.035, 0.2, 0.25), ember_hot, skip='z')

    def arm():
        m = Mesh(ao=0.7)
        m.taper(-0.46, 0.02, 0.17, 0.18, 0.2, 0.22, cloth, caps='')
        m.taper(-0.72, -0.44, 0.2, 0.2, 0.22, 0.24, steel, caps='yY')         # gauntlet
        return m

    def leg():
        m = Mesh(ao=0.6)
        m.taper(-0.60, 0.02, 0.2, 0.22, 0.24, 0.26, leather, caps='')
        m.taper(-0.94, -0.58, 0.24, 0.26, 0.25, 0.27, steel, caps='Y')        # greave
        m.box((-0.12, -0.94, 0.0), (0.12, -0.80, 0.26), steel)                # boot toe
        return m

    sword = Mesh(emissive=False, ao=1.0)
    sword.box((-0.035, -0.20, -0.035), (0.035, 0.06, 0.035), leather)          # grip
    sword.box((-0.17, 0.06, -0.05), (0.17, 0.12, 0.05), gold)                 # guard
    sword.octa((0, -0.24, 0), (0.06, 0.06, 0.06), gold)                       # pommel
    # Blade: a flat diamond section, hot at the core.
    y0, y1, w, t = 0.12, 1.32, 0.105, 0.035
    for sx in (-1, 1):
        for sz in (-1, 1):
            a, b = (sx * w, y0, 0), (0, y0, sz * t)
            c, d = (0, y1 - 0.18, sz * t * 0.6), (sx * w * 0.8, y1 - 0.2, 0)
            tip = (0, y1, 0)
            mid = (0, (y0 + y1) / 2, 0)
            sword.poly_out([a, b, c, d], mid, ember, cols=[ember, ember_hot, ember_hot, ember])
            sword.poly_out([d, c, tip], mid, ember_hot)

    cape = Mesh(ao=0.55)
    cape.poly([(-0.30, 0.0, 0.0), (0.30, 0.0, 0.0), (0.42, -0.95, -0.14), (-0.42, -0.95, -0.14)], cloth_dk)
    cape.poly([(0.30, 0.0, 0.0), (-0.30, 0.0, 0.0), (-0.42, -0.95, -0.14), (0.42, -0.95, -0.14)], cloth)

    rig('PL', [
        ('TORSO', torso, None, (0.0, 1.00, 0.0)),
        ('HEAD', head, 'TORSO', (0.0, 0.68, 0.02)),
        ('ARM_L', arm(), 'TORSO', (-0.44, 0.56, 0.0)),
        ('ARM_R', arm(), 'TORSO', (0.44, 0.56, 0.0)),
        ('SWORD', sword, 'ARM_R', (0.0, -0.64, 0.06)),
        ('LEG_L', leg(), None, (-0.16, 0.96, 0.0)),
        ('LEG_R', leg(), None, (0.16, 0.96, 0.0)),
        ('CAPE', cape, 'TORSO', (0.0, 0.62, -0.21)),
    ])


# ---------------------------------------------------------------------------
# Brine Husk: a drowned labourer crusted in salt. Hunched, long-armed.
# ---------------------------------------------------------------------------
def build_husk():
    flesh, flesh_dk = rgb('8fa596'), rgb('5f7468')
    rag, salt, eye = rgb('4b4a40'), rgb('e6ebe0'), rgb('c8fff0')

    body = Mesh()
    body.taper(0.0, 0.58, 0.44, 0.30, 0.60, 0.38, flesh, c1=(0, 0.16))        # leaning chest
    body.taper(-0.34, 0.02, 0.50, 0.36, 0.44, 0.30, rag, caps='')             # rags
    body.prism(5, 0.50, 0.86, 0.19, 0.15, flesh_dk, c0=(0, 0.26), c1=(0, 0.36))  # head, thrust forward
    body.box((-0.11, 0.62, 0.42), (0.11, 0.70, 0.5), rgb('1a2420'), skip='z')
    for sx in (-1, 1):
        body.box((sx * 0.07 - 0.03, 0.64, 0.49), (sx * 0.07 + 0.03, 0.69, 0.515), eye, skip='z')
    # Salt crystals growing from the back and one shoulder.
    body.prism(4, 0.50, 0.92, 0.10, 0.0, salt, c0=(-0.22, 0.02), c1=(-0.34, -0.10))
    body.prism(4, 0.46, 0.78, 0.08, 0.0, salt, c0=(0.10, -0.08), c1=(0.16, -0.26))
    body.prism(4, 0.40, 0.66, 0.07, 0.0, salt, c0=(-0.06, -0.12), c1=(-0.10, -0.30))

    def arm():
        m = Mesh(ao=0.7)
        m.taper(-0.50, 0.02, 0.13, 0.14, 0.17, 0.18, flesh, caps='')
        m.taper(-0.86, -0.48, 0.17, 0.18, 0.13, 0.14, flesh_dk, caps='')
        m.prism(3, -1.04, -0.84, 0.0, 0.10, salt, caps='Y')                   # claw
        return m

    def leg():
        m = Mesh(ao=0.6)
        m.taper(-0.80, 0.02, 0.16, 0.18, 0.2, 0.22, rag, caps='')
        m.box((-0.1, -0.80, -0.04), (0.1, -0.70, 0.22), flesh_dk)
        return m

    rig('HUSK', [
        ('BODY', body, None, (0.0, 0.84, 0.0)),
        ('ARM_L', arm(), 'BODY', (-0.33, 0.50, 0.16)),
        ('ARM_R', arm(), 'BODY', (0.33, 0.50, 0.16)),
        ('LEG_L', leg(), None, (-0.14, 0.80, 0.0)),
        ('LEG_R', leg(), None, (0.14, 0.80, 0.0)),
    ])


# ---------------------------------------------------------------------------
# Salt Spitter: a squat, bloated thing with a throat sac and a snout.
# ---------------------------------------------------------------------------
def build_spitter():
    hide, hide_dk = rgb('a3a84a'), rgb('5d6a34')
    sac, maw, eye = rgb('e8e08a'), rgb('2a1820'), rgb('ff5040')

    body = Mesh()
    body.prism(6, 0.22, 0.50, 0.36, 0.50, hide_dk, caps='y')
    body.prism(6, 0.50, 0.86, 0.50, 0.32, hide, squash=1.0)
    for i in range(3):                                                        # three stub legs
        a = math.radians(60 + i * 120)
        cx, cz = math.sin(a) * 0.34, math.cos(a) * 0.34
        body.taper(0.0, 0.30, 0.16, 0.16, 0.2, 0.2, hide_dk, c0=(cx * 1.2, cz * 1.2), c1=(cx, cz), caps='')
    for sx in (-1, 1):                                                        # eyes on top
        body.octa((sx * 0.17, 0.86, 0.14), (0.07, 0.07, 0.07), eye)
    for i in range(4):                                                        # spines
        body.prism(3, 0.78, 1.02, 0.05, 0.0, rgb('e6ebe0'), c0=(-0.2 + i * 0.13, -0.2), c1=(-0.24 + i * 0.15, -0.34))

    snout = Mesh(ao=0.85)
    snout.prism(5, 0.0, 0.46, 0.17, 0.12, hide, caps='')
    snout.prism(5, 0.44, 0.47, 0.12, 0.12, maw)
    snout.rot_x(62)                                                           # points forward and up

    throat = Mesh(ao=0.9)
    throat.octa((0, 0, 0), (0.24, 0.2, 0.2), sac, top=scale_col(sac, 1.05))

    rig('SPIT', [
        ('BODY', body, None, (0.0, 0.0, 0.0)),
        ('SNOUT', snout, 'BODY', (0.0, 0.66, 0.30)),
        ('SAC', throat, 'BODY', (0.0, 0.46, 0.44)),
    ])


# ---------------------------------------------------------------------------
# Tidebound Brute: a barnacled giant with anchor-weight fists.
# ---------------------------------------------------------------------------
def build_brute():
    hide, hide_dk = rgb('56677a'), rgb('34414f')
    shell, rust, helm, eye = rgb('9a927c'), rgb('8a4f30'), rgb('2a2e36'), rgb('ffb040')

    torso = Mesh()
    torso.taper(0.0, 0.95, 0.80, 0.56, 1.30, 0.74, hide, c1=(0, 0.10))
    torso.taper(-0.30, 0.02, 0.86, 0.60, 0.80, 0.56, hide_dk, caps='')
    for sx in (-1, 1):                                                        # barnacle plates
        torso.taper(0.84, 1.14, 0.56, 0.62, 0.34, 0.40, shell, c0=(sx * 0.56, 0.05), c1=(sx * 0.62, 0.02))
        torso.prism(4, 1.10, 1.38, 0.09, 0.0, shell, c0=(sx * 0.62, 0.02), c1=(sx * 0.74, -0.04))
    torso.box((-0.30, 0.30, 0.34), (0.30, 0.62, 0.42), shell, skip='z')        # chest plate
    torso.prism(4, 0.70, 1.20, 0.12, 0.0, shell, c0=(0.0, -0.30), c1=(0.0, -0.52))

    head = Mesh(ao=0.85)
    head.taper(0.0, 0.34, 0.34, 0.34, 0.26, 0.28, helm)
    head.box((-0.13, 0.12, 0.165), (0.13, 0.19, 0.185), eye, skip='z')         # visor glow
    for sx in (-1, 1):                                                        # horns
        head.prism(4, 0.22, 0.50, 0.07, 0.0, shell, c0=(sx * 0.17, 0), c1=(sx * 0.36, 0.06))

    def arm():
        m = Mesh(ao=0.65)
        m.taper(-0.62, 0.04, 0.26, 0.28, 0.32, 0.34, hide, caps='')
        m.taper(-1.10, -0.60, 0.34, 0.36, 0.26, 0.28, hide_dk, caps='')
        m.box((-0.24, -1.46, -0.24), (0.24, -1.06, 0.24), rust)               # weight
        m.box((-0.30, -1.34, -0.07), (0.30, -1.18, 0.07), scale_col(rust, 0.8))
        return m

    def leg():
        m = Mesh(ao=0.6)
        m.taper(-0.86, 0.02, 0.32, 0.34, 0.36, 0.38, hide_dk, caps='')
        m.box((-0.2, -0.90, -0.1), (0.2, -0.74, 0.34), helm)
        return m

    rig('BRUTE', [
        ('TORSO', torso, None, (0.0, 1.14, 0.0)),
        ('HEAD', head, 'TORSO', (0.0, 0.94, 0.16)),
        ('ARM_L', arm(), 'TORSO', (-0.72, 0.84, 0.06)),
        ('ARM_R', arm(), 'TORSO', (0.72, 0.84, 0.06)),
        ('LEG_L', leg(), None, (-0.30, 0.90, 0.0)),
        ('LEG_R', leg(), None, (0.30, 0.90, 0.0)),
    ])


# ---------------------------------------------------------------------------
# The Drowned Prior: a robed, floating abbot with a mitre and a censer-staff.
# ---------------------------------------------------------------------------
def build_prior():
    robe, robe_dk = rgb('3a2a4e'), rgb('1e1630')
    trim, bone, glow = rgb('b09448'), rgb('b9c9c0'), rgb('50ffd8')
    mitre = rgb('4a3462')

    lower = Mesh(ao=0.45)
    lower.prism(8, 0.0, 1.15, 0.78, 0.40, robe_dk, caps='')
    for i in range(8):                                                        # tattered hem
        a0 = 2 * math.pi * i / 8
        a1 = 2 * math.pi * (i + 1) / 8
        am = (a0 + a1) / 2
        p0 = (math.sin(a0) * 0.78, 0.0, math.cos(a0) * 0.78)
        p1 = (math.sin(a1) * 0.78, 0.0, math.cos(a1) * 0.78)
        tip = (math.sin(am) * 0.84, -0.34 - 0.08 * (i % 3), math.cos(am) * 0.84)
        lower.tri(p1, p0, tip, robe_dk)
        lower.tri(p0, p1, tip, robe)

    torso = Mesh(ao=0.7)
    torso.taper(0.0, 0.85, 0.66, 0.46, 0.92, 0.52, robe, front=mix(robe, trim, 0.1))
    torso.box((-0.10, 0.0, 0.235), (0.10, 0.85, 0.275), trim, skip='z')        # stole
    for sx in (-1, 1):
        torso.taper(0.74, 0.96, 0.44, 0.50, 0.26, 0.32, mitre, c0=(sx * 0.42, 0), c1=(sx * 0.48, 0))
    torso.box((-0.2, 0.84, -0.16), (0.2, 0.96, 0.16), robe_dk)

    head = Mesh(ao=0.85)
    head.taper(0.0, 0.34, 0.26, 0.28, 0.32, 0.32, bone)                       # skull
    head.box((-0.12, 0.13, 0.16), (-0.03, 0.22, 0.18), glow, skip='z')
    head.box((0.03, 0.13, 0.16), (0.12, 0.22, 0.18), glow, skip='z')
    head.box((-0.08, 0.0, 0.13), (0.08, 0.07, 0.17), rgb('20242a'), skip='z')  # jaw gap
    head.taper(0.32, 0.86, 0.38, 0.30, 0.04, 0.26, mitre, front=mix(mitre, trim, 0.25))
    head.box((-0.2, 0.32, -0.16), (0.2, 0.40, 0.16), trim)

    def arm():
        m = Mesh(ao=0.6)
        m.taper(-0.62, 0.04, 0.34, 0.36, 0.26, 0.28, robe, caps='')           # wide sleeve
        m.taper(-0.84, -0.60, 0.11, 0.12, 0.13, 0.14, bone, caps='y')         # bony hand
        return m

    staff = Mesh(ao=1.0)
    staff.box((-0.035, -1.50, -0.035), (0.035, 1.05, 0.035), rgb('5a4634'))
    staff.box((-0.035, 1.05, -0.035), (0.30, 1.12, 0.035), trim)              # crook
    staff.box((0.23, 0.82, -0.035), (0.30, 1.05, 0.035), trim)
    staff.box((0.255, 0.50, -0.01), (0.275, 0.82, 0.01), rgb('8a8a8a'))       # chain
    staff.octa((0.265, 0.38, 0), (0.14, 0.16, 0.14), glow)                    # censer

    rig('PRIOR', [
        ('ROBE', lower, None, (0.0, 0.55, 0.0)),
        ('TORSO', torso, 'ROBE', (0.0, 1.10, 0.0)),
        ('HEAD', head, 'TORSO', (0.0, 0.94, 0.04)),
        ('ARM_L', arm(), 'TORSO', (-0.52, 0.80, 0.0)),
        ('ARM_R', arm(), 'TORSO', (0.52, 0.80, 0.0)),
        ('STAFF', staff, 'ARM_R', (0.0, -0.72, 0.08)),
    ])


# ---------------------------------------------------------------------------
# Props, pickups and projectiles.
# ---------------------------------------------------------------------------
def build_props():
    wood, iron, gold = rgb('5a3c24'), rgb('4a4e56'), rgb('d0a444')

    chest = Mesh(ao=0.6)
    chest.box((-0.55, 0.0, -0.36), (0.55, 0.46, 0.36), wood, top=rgb('1a1210'))
    for x in (-0.5, 0.0, 0.5):
        chest.box((x - 0.06, 0.0, -0.38), (x + 0.06, 0.48, 0.38), iron)
    chest.box((-0.08, 0.26, 0.36), (0.08, 0.44, 0.41), gold, skip='z')
    reg('CHEST', chest)

    lid = Mesh(ao=0.8)                                                        # pivots on its back edge
    lid.taper(0.0, 0.26, 1.10, 0.72, 0.96, 0.40, wood, c0=(0, 0.36), c1=(0, 0.36))
    for x in (-0.5, 0.0, 0.5):
        lid.taper(0.0, 0.28, 0.12, 0.76, 0.12, 0.44, iron, c0=(x, 0.36), c1=(x, 0.36))
    reg('CHEST_LID', lid)

    gate = Mesh(ao=0.55)                                                      # one 2 m portcullis section
    for i in range(5):
        x = -0.8 + i * 0.4
        gate.box((x - 0.06, 0.0, -0.06), (x + 0.06, 2.3, 0.06), iron)
        gate.prism(4, -0.22, 0.0, 0.0, 0.085, iron, c0=(x, 0), c1=(x, 0), caps='')
    for y in (0.55, 1.35, 2.1):
        gate.box((-1.0, y - 0.06, -0.08), (1.0, y + 0.06, 0.08), scale_col(iron, 0.8))
    reg('GATE', gate)

    sconce = Mesh(ao=0.8)                                                     # wall torch bracket, faces +Z
    sconce.box((-0.05, -0.34, 0.0), (0.05, -0.26, 0.26), iron)
    sconce.prism(5, -0.36, 0.0, 0.05, 0.11, iron, c0=(0, 0.26), c1=(0, 0.26))
    reg('SCONCE', sconce)

    flame = Mesh(emissive=True)
    flame.octa((0, 0.22, 0), (0.13, 0.30, 0.13), rgb('ff7a1e'), top=rgb('ffe08a'))
    flame.octa((0, 0.14, 0), (0.08, 0.16, 0.08), rgb('fff0c0'))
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

    it_weapon = Mesh(ao=1.0)
    it_weapon.box((-0.04, 0.0, -0.04), (0.04, 0.22, 0.04), rgb('5a3c24'))
    it_weapon.box((-0.16, 0.22, -0.05), (0.16, 0.28, 0.05), rgb('c8c8d0'))
    it_weapon.taper(0.28, 0.95, 0.14, 0.05, 0.03, 0.02, rgb('e8e8f0'))
    reg('ITEM_WEAPON', it_weapon)

    it_armor = Mesh(ao=0.8)
    it_armor.taper(0.0, 0.48, 0.40, 0.24, 0.58, 0.3, rgb('e0e0e8'))
    for sx in (-1, 1):
        it_armor.box((sx * 0.29 - 0.12, 0.38, -0.14), (sx * 0.29 + 0.12, 0.54, 0.14), rgb('c0c0cc'))
    reg('ITEM_ARMOR', it_armor)

    it_charm = Mesh(ao=1.0)
    it_charm.octa((0, 0.3, 0), (0.17, 0.26, 0.10), rgb('f0f0f8'))
    it_charm.box((-0.03, 0.54, -0.03), (0.03, 0.66, 0.03), rgb('c8c8d0'))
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

    disc = Mesh(emissive=True)
    for i in range(N):
        disc.poly([(0, 0, 0), ring_pt(i, 1), ring_pt(i + 1, 1)], W)
    reg('DISC', disc)

    soft = Mesh(emissive=True)                                                # opaque centre, clear rim
    for i in range(N):
        soft.poly([(0, 0, 0), ring_pt(i, 1), ring_pt(i + 1, 1)], W, alphas=[255, 0, 0])
    reg('DISC_SOFT', soft)

    ring = Mesh(emissive=True)
    for i in range(N):
        ring.poly([ring_pt(i, 0.86), ring_pt(i, 1), ring_pt(i + 1, 1), ring_pt(i + 1, 0.86)], W)
    reg('RING', ring)

    # Melee cone: 120 degrees wide, pointing +Z, fading toward the centre.
    cone = Mesh(emissive=True)
    seg = 6
    for i in range(seg):
        a0 = math.radians(-60 + 120 * i / seg)
        a1 = math.radians(-60 + 120 * (i + 1) / seg)
        cone.poly([(0, 0, 0), (math.sin(a0), 0, math.cos(a0)), (math.sin(a1), 0, math.cos(a1))],
                  W, alphas=[60, 255, 255])
    reg('CONE', cone)

    # Sword slash: a crescent covering 150 degrees, bright on its outer edge.
    slash = Mesh(emissive=True)
    seg = 8
    for i in range(seg):
        t0, t1 = i / seg, (i + 1) / seg
        a0, a1 = math.radians(-75 + 150 * t0), math.radians(-75 + 150 * t1)
        w0, w1 = math.sin(math.pi * t0), math.sin(math.pi * t1)
        i0 = (math.sin(a0) * (1 - 0.42 * w0), 0, math.cos(a0) * (1 - 0.42 * w0))
        i1 = (math.sin(a1) * (1 - 0.42 * w1), 0, math.cos(a1) * (1 - 0.42 * w1))
        o0, o1 = (math.sin(a0), 0, math.cos(a0)), (math.sin(a1), 0, math.cos(a1))
        slash.poly([i0, o0, o1, i1], W, alphas=[0, int(255 * w0), int(255 * w1), 0])
    reg('SLASH', slash)

    # Unit strip along +Z (charge lanes, aim lines): 1 wide, 1 long.
    strip = Mesh(emissive=True)
    strip.poly([(-0.5, 0, 0), (-0.5, 0, 1), (0.5, 0, 1), (0.5, 0, 0)], W, alphas=[255, 90, 90, 255])
    reg('STRIP', strip)

    # Loot beam: two crossed upright quads fading toward the top.
    beam = Mesh(emissive=True)
    for ang in (0, 90):
        b = Mesh(emissive=True)
        b.poly([(-0.5, 0, 0), (0.5, 0, 0), (0.5, 1, 0), (-0.5, 1, 0)], W, alphas=[230, 230, 0, 0])
        b.poly([(0.5, 0, 0), (-0.5, 0, 0), (-0.5, 1, 0), (0.5, 1, 0)], W, alphas=[230, 230, 0, 0])
        beam.add(b.rot_y(ang + 45))
    reg('BEAM', beam)

    # Fire wave: an upright crescent that travels along +Z.
    wave = Mesh(emissive=True)
    seg = 6
    hot, core = rgb('ff6a14'), rgb('ffe890')
    for i in range(seg):
        a0 = math.radians(-70 + 140 * i / seg)
        a1 = math.radians(-70 + 140 * (i + 1) / seg)
        b0, b1 = (math.sin(a0), 0, math.cos(a0) - 0.6), (math.sin(a1), 0, math.cos(a1) - 0.6)
        t0, t1 = (b0[0] * 0.9, 1.0, b0[2] - 0.2), (b1[0] * 0.9, 1.0, b1[2] - 0.2)
        wave.poly([b0, b1, t1, t0], hot, cols=[core, core, hot, hot], alphas=[255, 255, 40, 40])
        wave.poly([b1, b0, t0, t1], hot, cols=[core, core, hot, hot], alphas=[255, 255, 40, 40])
    reg('WAVE', wave)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else 'build/gen'
    os.makedirs(out, exist_ok=True)
    build_player()
    build_husk()
    build_spitter()
    build_brute()
    build_prior()
    build_props()
    build_decals()
    n, tris, verts = write_c(MESHES, RIGS, os.path.join(out, 'meshes.c'), os.path.join(out, 'meshes.h'))
    print('gen_meshes: %d meshes, %d triangles, %d vertices' % (n, tris, verts))


if __name__ == '__main__':
    main()
