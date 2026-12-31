"""Tiny low-poly modelling kit used by gen_meshes.py.

Models are built from a handful of primitives (boxes, tapered boxes, prisms,
octahedra), coloured per face, and written out as Tiny3D vertex buffers in C.
Standard library only, so the build needs nothing beyond python3.

Conventions: metres, Y up, a model faces +Z. Faces are wound counter-clockwise
seen from outside, which is also Tiny3D's front-face order.
"""
import math

UNITS_PER_M = 64      # model units per metre (the game scales models by 1/4)
MAX_BATCH = 70        # Tiny3D vertex cache size


def rgb(hexstr):
    hexstr = hexstr.lstrip('#')
    return tuple(int(hexstr[i:i + 2], 16) for i in (0, 2, 4))


def mix(a, b, t):
    return tuple(a[i] + (b[i] - a[i]) * t for i in range(3))


def scale_col(c, f):
    return tuple(min(255.0, c[i] * f) for i in range(3))


def _sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def _norm(v):
    l = math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
    return (0.0, 1.0, 0.0) if l < 1e-9 else (v[0] / l, v[1] / l, v[2] / l)


class Mesh:
    """A bag of flat-shaded polygons. Each face: (points, colours, alphas)."""

    def __init__(self, ao=0.62, emissive=False):
        self.faces = []
        self.ao = ao              # brightness multiplier at the model's lowest point
        self.emissive = emissive  # drawn unlit (flames, projectiles, decals)

    # ---- primitives -------------------------------------------------------

    def poly(self, pts, col, alpha=255, cols=None, alphas=None):
        n = len(pts)
        cs = list(cols) if cols else [col] * n
        al = list(alphas) if alphas else [alpha] * n
        self.faces.append(([tuple(map(float, p)) for p in pts], cs, al))
        return self

    def poly_out(self, pts, centre, col, cols=None, alphas=None):
        """Like poly(), but winds the face so it points away from `centre`."""
        n = _cross(_sub(pts[1], pts[0]), _sub(pts[2], pts[0]))
        mid = tuple(sum(p[i] for p in pts) / len(pts) for i in range(3))
        d = _sub(mid, centre)
        if n[0] * d[0] + n[1] * d[1] + n[2] * d[2] < 0:
            pts = list(reversed(pts))
            cols = list(reversed(cols)) if cols else None
            alphas = list(reversed(alphas)) if alphas else None
        return self.poly(pts, col, cols=cols, alphas=alphas)

    def quad(self, a, b, c, d, col, **kw):
        return self.poly([a, b, c, d], col, **kw)

    def tri(self, a, b, c, col, **kw):
        return self.poly([a, b, c], col, **kw)

    def box(self, lo, hi, col, top=None, bottom=None, skip=''):
        """Axis-aligned box. `skip` lists faces to omit: any of 'xXyYzZ'
        (lower-case = negative side)."""
        x0, y0, z0 = lo
        x1, y1, z1 = hi
        top = top or col
        bottom = bottom or scale_col(col, 0.6)
        if 'Z' not in skip:
            self.quad((x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1), col)
        if 'z' not in skip:
            self.quad((x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0), scale_col(col, 0.8))
        if 'X' not in skip:
            self.quad((x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1), scale_col(col, 0.92))
        if 'x' not in skip:
            self.quad((x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0), scale_col(col, 0.86))
        if 'Y' not in skip:
            self.quad((x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0), top)
        if 'y' not in skip:
            self.quad((x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1), bottom)
        return self

    def taper(self, y0, y1, w0, d0, w1, d1, col, c0=(0, 0), c1=None, top=None,
              caps='Y', front=None):
        """Four-sided frustum: a w0 x d0 rectangle at y0 centred on c0 = (x, z),
        rising to a w1 x d1 rectangle at y1 centred on c1."""
        c1 = c1 or c0
        b = [(c0[0] - w0 / 2, y0, c0[1] + d0 / 2), (c0[0] + w0 / 2, y0, c0[1] + d0 / 2),
             (c0[0] + w0 / 2, y0, c0[1] - d0 / 2), (c0[0] - w0 / 2, y0, c0[1] - d0 / 2)]
        t = [(c1[0] - w1 / 2, y1, c1[1] + d1 / 2), (c1[0] + w1 / 2, y1, c1[1] + d1 / 2),
             (c1[0] + w1 / 2, y1, c1[1] - d1 / 2), (c1[0] - w1 / 2, y1, c1[1] - d1 / 2)]
        shades = [1.0, 0.92, 0.8, 0.86]   # front, right, back, left
        for i in range(4):
            j = (i + 1) % 4
            c = (front if (front and i == 0) else col)
            self.quad(b[i], b[j], t[j], t[i], scale_col(c, shades[i]))
        if 'Y' in caps:
            self.quad(t[0], t[1], t[2], t[3], top or col)
        if 'y' in caps:
            self.quad(b[3], b[2], b[1], b[0], scale_col(col, 0.6))
        return self

    def prism(self, n, y0, y1, r0, r1, col, c0=(0, 0), c1=None, top=None, caps='Y',
              phase=0.0, squash=1.0):
        """n-sided frustum or cone (r1 = 0). `squash` scales the Z radius."""
        c1 = c1 or c0
        ring0, ring1 = [], []
        for i in range(n):
            a = phase + 2 * math.pi * i / n
            ring0.append((c0[0] + math.sin(a) * r0, y0, c0[1] + math.cos(a) * r0 * squash))
            ring1.append((c1[0] + math.sin(a) * r1, y1, c1[1] + math.cos(a) * r1 * squash))
        for i in range(n):
            j = (i + 1) % n
            a = phase + 2 * math.pi * (i + 0.5) / n
            shade = 0.84 + 0.16 * math.cos(a)        # lighter toward +Z
            c = scale_col(col, shade)
            if r1 <= 1e-6:
                self.tri(ring0[i], ring0[j], ring1[i], c)
            elif r0 <= 1e-6:
                self.tri(ring0[i], ring1[j], ring1[i], c)
            else:
                self.quad(ring0[i], ring0[j], ring1[j], ring1[i], c)
        if 'Y' in caps and r1 > 1e-6:
            self.poly(ring1, top or col)
        if 'y' in caps and r0 > 1e-6:
            self.poly(list(reversed(ring0)), scale_col(col, 0.6))
        return self

    def octa(self, c, r, col, top=None):
        """Octahedron with radii r = (rx, ry, rz)."""
        cx, cy, cz = c
        rx, ry, rz = r
        eq = [(cx + rx, cy, cz), (cx, cy, cz + rz), (cx - rx, cy, cz), (cx, cy, cz - rz)]
        up, dn = (cx, cy + ry, cz), (cx, cy - ry, cz)
        for i in range(4):
            j = (i + 1) % 4
            s = 1.0 - 0.1 * i
            self.tri(eq[j], eq[i], up, scale_col(top or col, s))
            self.tri(eq[i], eq[j], dn, scale_col(col, 0.7 * s))
        return self

    # ---- transforms -------------------------------------------------------

    def _map(self, fn):
        self.faces = [([fn(p) for p in pts], cs, al) for pts, cs, al in self.faces]
        return self

    def move(self, dx=0.0, dy=0.0, dz=0.0):
        return self._map(lambda p: (p[0] + dx, p[1] + dy, p[2] + dz))

    def rot_x(self, deg):
        c, s = math.cos(math.radians(deg)), math.sin(math.radians(deg))
        return self._map(lambda p: (p[0], p[1] * c - p[2] * s, p[1] * s + p[2] * c))

    def rot_y(self, deg):
        c, s = math.cos(math.radians(deg)), math.sin(math.radians(deg))
        return self._map(lambda p: (p[0] * c + p[2] * s, p[1], -p[0] * s + p[2] * c))

    def rot_z(self, deg):
        c, s = math.cos(math.radians(deg)), math.sin(math.radians(deg))
        return self._map(lambda p: (p[0] * c - p[1] * s, p[0] * s + p[1] * c, p[2]))

    def scale(self, sx, sy=None, sz=None):
        sy = sx if sy is None else sy
        sz = sx if sz is None else sz
        flip = (sx * sy * sz) < 0
        self._map(lambda p: (p[0] * sx, p[1] * sy, p[2] * sz))
        if flip:
            self.faces = [(list(reversed(pts)), list(reversed(cs)), list(reversed(al)))
                          for pts, cs, al in self.faces]
        return self

    def add(self, other):
        self.faces.extend(other.faces)
        return self

    def mirrored_x(self):
        m = Mesh(self.ao, self.emissive)
        m.faces = [(list(pts), list(cs), list(al)) for pts, cs, al in self.faces]
        return m.scale(-1, 1, 1)

    # ---- output -----------------------------------------------------------

    def bounds_y(self):
        ys = [p[1] for pts, _, _ in self.faces for p in pts]
        return (min(ys), max(ys)) if ys else (0.0, 1.0)

    def triangles(self):
        """Yield triangles as three (pos, normal, rgba) vertices, Tiny3D order."""
        y0, y1 = self.bounds_y()
        span = max(y1 - y0, 1e-6)
        for pts, cs, al in self.faces:
            n = _norm(_cross(_sub(pts[1], pts[0]), _sub(pts[2], pts[0])))
            verts = []
            for p, c, a in zip(pts, cs, al):
                f = 1.0 if self.emissive else self.ao + (1.0 - self.ao) * ((p[1] - y0) / span)
                col = tuple(int(max(0, min(255, round(ch * f)))) for ch in c) + (int(a),)
                pos = tuple(int(round(v * UNITS_PER_M)) for v in p)
                verts.append((pos, n, col))
            for i in range(1, len(verts) - 1):
                yield (verts[0], verts[i], verts[i + 1])


def pack_normal(n):
    x = max(-16, min(15, int(round(n[0] * 15.5))))
    y = max(-32, min(31, int(round(n[1] * 31.5))))
    z = max(-16, min(15, int(round(n[2] * 15.5))))
    return ((x & 0x1F) << 11) | ((y & 0x3F) << 5) | (z & 0x1F)


def batch_mesh(mesh):
    """Split a mesh into batches of <= MAX_BATCH unique vertices.
    Returns [(verts, tris)], tris indexing into that batch's verts."""
    batches = []
    verts, index, tris = [], {}, []
    for tri in mesh.triangles():
        keys = [(v[0], pack_normal(v[1]), v[2]) for v in tri]
        new = [k for k in dict.fromkeys(keys) if k not in index]
        if len(verts) + len(new) > MAX_BATCH:
            batches.append((verts, tris))
            verts, index, tris = [], {}, []
        ids = []
        for k in keys:
            if k not in index:
                index[k] = len(verts)
                verts.append(k)
            ids.append(index[k])
        if len(set(ids)) == 3:
            tris.append(tuple(ids))
    if tris:
        batches.append((verts, tris))
    return batches


def write_c(meshes, rigs, out_c, out_h):
    """meshes: [(NAME, Mesh)], rigs: [(NAME, [(PART, mesh_name, parent, pivot)])]."""
    h = ['// Generated by tools/gen_meshes.py - do not edit.',
         '#ifndef GEN_MESHES_H', '#define GEN_MESHES_H',
         '#include <stdint.h>', '#include <t3d/t3d.h>', '',
         'typedef struct { const T3DVertPacked *verts; const uint8_t *tris;',
         '                 uint16_t vert_count, tri_count; } MeshBatch;',
         'typedef struct { const MeshBatch *batches; uint8_t batch_count, emissive;',
         '                 uint16_t tri_count; } MeshDef;',
         'typedef struct { uint8_t mesh; int8_t parent; float pivot[3]; } RigPart;', '',
         'enum {']
    for name, _ in meshes:
        h.append('  MESH_%s,' % name)
    h += ['  MESH_COUNT', '};', '', 'extern const MeshDef MESH_DEFS[MESH_COUNT];', '']

    c = ['// Generated by tools/gen_meshes.py - do not edit.', '#include "meshes.h"', '']
    defs = []
    total_tris = total_verts = 0
    for name, mesh in meshes:
        batches = batch_mesh(mesh)
        rows = []
        tri_total = 0
        for bi, (verts, tris) in enumerate(batches):
            vs = list(verts)
            if len(vs) % 2:
                vs.append(vs[-1])
            c.append('static const T3DVertPacked %s_v%d[] = {' % (name.lower(), bi))
            for i in range(0, len(vs), 2):
                a, b = vs[i], vs[i + 1]
                c.append('  {{%d,%d,%d},0x%04X,{%d,%d,%d},0x%04X,0x%02X%02X%02X%02X,0x%02X%02X%02X%02X,{0,0},{0,0}},'
                         % (a[0] + (a[1],) + b[0] + (b[1],) + a[2] + b[2]))
            c.append('};')
            c.append('static const uint8_t %s_t%d[] = {%s};'
                     % (name.lower(), bi, ','.join('%d,%d,%d' % t for t in tris)))
            rows.append('{%s_v%d, %s_t%d, %d, %d}' % (name.lower(), bi, name.lower(), bi,
                                                       len(verts), len(tris)))
            tri_total += len(tris)
            total_verts += len(verts)
        total_tris += tri_total
        c.append('static const MeshBatch %s_b[] = {%s};' % (name.lower(), ', '.join(rows)))
        c.append('')
        defs.append('  {%s_b, %d, %d, %d},' % (name.lower(), len(batches),
                                               1 if mesh.emissive else 0, tri_total))
    c.append('const MeshDef MESH_DEFS[MESH_COUNT] = {')
    c += defs
    c.append('};')
    c.append('')

    for rig_name, parts in rigs:
        h.append('enum {')
        for part, _, _, _ in parts:
            h.append('  %s_%s,' % (rig_name, part))
        h.append('  %s_PARTS' % rig_name)
        h.append('};')
        h.append('extern const RigPart RIG_%s[%s_PARTS];' % (rig_name, rig_name))
        h.append('')
        names = [p[0] for p in parts]
        c.append('const RigPart RIG_%s[%s_PARTS] = {' % (rig_name, rig_name))
        for part, mesh_name, parent, pivot in parts:
            pi = names.index(parent) if parent else -1
            c.append('  {MESH_%s, %d, {%.4ff, %.4ff, %.4ff}},'
                     % (mesh_name, pi, pivot[0], pivot[1], pivot[2]))
        c.append('};')
        c.append('')

    h.append('#endif')
    with open(out_c, 'w') as f:
        f.write('\n'.join(c) + '\n')
    with open(out_h, 'w') as f:
        f.write('\n'.join(h) + '\n')
    return len(meshes), total_tris, total_verts
