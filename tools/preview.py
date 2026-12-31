#!/usr/bin/env python3
"""Developer preview: software-renders the character rigs in their rest pose.

Usage: preview.py OUT.png [RIG ...]        (needs Pillow; not part of the build)

Each rig is drawn from the game camera's elevation, front and back, large and
at roughly its in-game pixel size, with the same kind of lighting the game
uses. Back-facing triangles show up magenta, which catches winding mistakes
before a ROM is built.
"""
import math
import os
import sys

from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_meshes  # noqa: E402
from meshlib import UNITS_PER_M  # noqa: E402

ELEV = math.radians(48)
KEY = (-0.45, 0.80, 0.40)          # view-space directions (x right, y up, z to camera)
RIM = (0.55, 0.35, -0.75)
AMBIENT = (0.42, 0.40, 0.48)
KEY_COL = (0.95, 0.82, 0.66)
RIM_COL = (0.30, 0.42, 0.55)


def norm(v):
    l = math.sqrt(sum(c * c for c in v)) or 1.0
    return tuple(c / l for c in v)


def render(tris, px_per_m, size, bg=(22, 18, 20)):
    w, h = size
    img = [[bg] * w for _ in range(h)]
    zb = [[-1e9] * w for _ in range(h)]
    key, rim = norm(KEY), norm(RIM)
    ce, se = math.cos(ELEV), math.sin(ELEV)
    for tri, emissive in tris:
        pts = []
        for (p, n, col) in tri:
            x, y, z = p
            sx = w / 2 + x * px_per_m
            sy = h * 0.86 - (y * ce - z * se) * px_per_m
            depth = y * se + z * ce
            nv = (n[0], n[1] * ce - n[2] * se, n[1] * se + n[2] * ce)
            if emissive:
                c = col[:3]
            else:
                k = max(0.0, nv[0] * key[0] + nv[1] * key[1] + nv[2] * key[2])
                r = max(0.0, nv[0] * rim[0] + nv[1] * rim[1] + nv[2] * rim[2])
                c = tuple(min(255.0, col[i] * (AMBIENT[i] + KEY_COL[i] * k + RIM_COL[i] * r)) for i in range(3))
            pts.append((sx, sy, depth, c))
        (x0, y0, z0, c0), (x1, y1, z1, c1), (x2, y2, z2, c2) = pts
        area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)
        if abs(area) < 1e-9:
            continue
        back = area > 0                      # screen y points down, so CCW has negative area
        minx, maxx = max(0, int(min(x0, x1, x2))), min(w - 1, int(max(x0, x1, x2)) + 1)
        miny, maxy = max(0, int(min(y0, y1, y2))), min(h - 1, int(max(y0, y1, y2)) + 1)
        for py in range(miny, maxy + 1):
            for px in range(minx, maxx + 1):
                fx, fy = px + 0.5, py + 0.5
                w0 = ((x1 - fx) * (y2 - fy) - (x2 - fx) * (y1 - fy)) / area
                w1 = ((x2 - fx) * (y0 - fy) - (x0 - fx) * (y2 - fy)) / area
                w2 = 1.0 - w0 - w1
                if w0 < 0 or w1 < 0 or w2 < 0:
                    continue
                z = w0 * z0 + w1 * z1 + w2 * z2
                if back:
                    z -= 0.03                # let a coplanar front face win
                if z <= zb[py][px]:
                    continue
                zb[py][px] = z
                if back:
                    img[py][px] = (255, 0, 255)
                else:
                    img[py][px] = tuple(int(w0 * c0[i] + w1 * c1[i] + w2 * c2[i]) for i in range(3))
    out = Image.new('RGB', size)
    out.putdata([p for row in img for p in row])
    return out


def rig_tris(rig_name, yaw_deg):
    """All triangles of a rig in its rest pose, rotated by yaw."""
    meshes = dict(gen_meshes.MESHES)
    parts = dict(gen_meshes.RIGS)[rig_name]
    origin = {}
    cy, sy = math.cos(math.radians(yaw_deg)), math.sin(math.radians(yaw_deg))
    out = []
    for part, mesh_name, parent, pivot in parts:
        base = origin[parent] if parent else (0.0, 0.0, 0.0)
        o = origin[part] = tuple(base[i] + pivot[i] for i in range(3))
        mesh = meshes[mesh_name]
        for tri in mesh.triangles():
            verts = []
            for (pos, n, col, _st) in tri:
                p = tuple(pos[i] / UNITS_PER_M + o[i] for i in range(3))
                p = (p[0] * cy + p[2] * sy, p[1], -p[0] * sy + p[2] * cy)
                nr = (n[0] * cy + n[2] * sy, n[1], -n[0] * sy + n[2] * cy)
                verts.append((p, nr, col))
            out.append((verts, mesh.emissive))
    return out


def main():
    out_path = sys.argv[1]
    gen_meshes.build_all()
    names = sys.argv[2:] or [name for name, _ in gen_meshes.RIGS]
    heights = {'PL': 2.3, 'HUSK': 2.0, 'SPIT': 1.9, 'BRUTE': 2.7, 'PRIOR': 3.7}
    cell_w, cell_h = 250, 330
    sheet = Image.new('RGB', (cell_w * 3, cell_h * len(names)), (22, 18, 20))
    for row, name in enumerate(names):
        hm = heights.get(name, 2.2)
        big = (cell_h - 10) / (hm * 1.05)
        for col, yaw in enumerate((30, 205)):
            im = render(rig_tris(name, yaw), big, (cell_w, cell_h))
            sheet.paste(im, (col * cell_w, row * cell_h))
        small = render(rig_tris(name, 30), 32, (cell_w // 3, cell_h // 3), bg=(58, 44, 34))
        sheet.paste(small.resize((cell_w // 3 * 3, cell_h // 3 * 3), Image.NEAREST), (2 * cell_w, row * cell_h))
    sheet.save(out_path)
    print('wrote', out_path)


if __name__ == '__main__':
    main()
