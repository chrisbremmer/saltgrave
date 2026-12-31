#!/usr/bin/env python3
"""Developer preview: software-renders the character rigs in their rest pose.

Usage: preview.py OUT.png [RIG ...]        (needs Pillow; not part of the build)
       preview.py OUT.png --mesh MESH ...  (single meshes, e.g. CHEST GATE)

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


def mesh_tris(name, yaw_deg):
    """Triangles of one registered mesh, rotated by yaw."""
    mesh = dict(gen_meshes.MESHES)[name]
    cy, sy = math.cos(math.radians(yaw_deg)), math.sin(math.radians(yaw_deg))

    def turn(v):
        return (v[0] * cy + v[2] * sy, v[1], -v[0] * sy + v[2] * cy)
    return [([(turn(tuple(c / UNITS_PER_M for c in pos)), turn(n), col) for pos, n, col, _st in tri],
             mesh.emissive) for tri in mesh.triangles()]


def mesh_sheet(out_path, names):
    """--mesh: each mesh large at two angles, then at its in-game pixel size."""
    cell_w, cell_h = 250, 250
    sheet = Image.new('RGB', (cell_w * 3, cell_h * len(names)), (22, 18, 20))
    meshes = dict(gen_meshes.MESHES)
    for row, name in enumerate(names):
        reach = max(math.sqrt(sum(c * c for c in p)) for f in meshes[name].faces for p in f[0])

        def centred(yaw, px_per_m, size):
            # render() puts the origin near the bottom; slide the mesh to the middle.
            tris = mesh_tris(name, yaw)
            v = [p[1] * math.cos(ELEV) - p[2] * math.sin(ELEV) for t, _ in tris for p, _n, _c in t]
            dy = (0.36 * size[1] / px_per_m - (min(v) + max(v)) / 2) / math.cos(ELEV)
            tris = [([((p[0], p[1] + dy, p[2]), n, c) for p, n, c in t], e) for t, e in tris]
            return render(tris, px_per_m, size, bg=(70, 72, 82))
        for col, yaw in enumerate((-20, 35)):
            sheet.paste(centred(yaw, 100 / max(reach, 0.2), (cell_w, cell_h)), (col * cell_w, row * cell_h))
        small = centred(0, 31, (cell_w // 3, cell_h // 3))       # 31 px per metre, as in game
        sheet.paste(small.resize((cell_w // 3 * 3, cell_h // 3 * 3), Image.NEAREST), (2 * cell_w, row * cell_h))
        print(name, len(list(meshes[name].triangles())), 'triangles')
    sheet.save(out_path)
    print('wrote', out_path)


def main():
    out_path = sys.argv[1]
    gen_meshes.build_all()
    if sys.argv[2:3] == ['--mesh']:
        return mesh_sheet(out_path, sys.argv[3:])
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
