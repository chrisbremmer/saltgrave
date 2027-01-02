"""Low-poly modelling kit used by gen_meshes.py.

Models are built in code from lofted cross-sections, ellipsoids and a few hard
primitives, coloured per vertex, UV-mapped onto small tiling detail textures
and written out as Tiny3D vertex buffers in C. Normals are smoothed across
soft edges and kept hard across creases, so rounded forms shade smoothly while
plates and blades keep their edges. Standard library only.

Conventions: metres, Y up, a model faces +Z. Faces are wound counter-clockwise
seen from outside, which is also Tiny3D's front-face order.
"""
import math

UNITS_PER_M = 64      # model units per metre (the game scales models by 1/4)
MAX_BATCH = 70        # Tiny3D vertex cache size

# Detail textures a mesh can be drawn with, in enum order: small greyscale
# tiles that are multiplied by the vertex colour.
TEXTURES = ['plain', 'cloth', 'metal', 'leather', 'flesh', 'scale', 'bone', 'wood', 'stone']

# Authored character art, one sheet per character: greyscale like the tiles
# above, but painted for specific faces of one model (a face, a stole, armour
# plates) and addressed with explicit UVs. Painted in tools/art_<owner>.py.
ART_TEXTURES = ['hero_art', 'husk_art', 'spit_art', 'brute_art', 'prior_art']
TEXTURES += ART_TEXTURES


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


def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _norm(v):
    l = math.sqrt(_dot(v, v))
    return (0.0, 1.0, 0.0) if l < 1e-9 else (v[0] / l, v[1] / l, v[2] / l)


class Mesh:
    """A bag of polygons. Each face is [points, colours, alphas, uvs-or-None,
    smoothing group-or-None]. Faces in one smoothing group share normals
    wherever they touch; ungrouped faces smooth only across shallow edges."""

    def __init__(self, tex='plain', ao=0.7, emissive=False, crease=58.0, ppm=40.0):
        self.faces = []
        self.tex = tex            # detail texture this mesh is drawn with
        self.ao = ao              # brightness multiplier at the model's lowest point
        self.emissive = emissive  # drawn unlit (flames, projectiles, decals)
        self.crease = crease      # edges sharper than this many degrees stay hard
        self.ppm = ppm            # texels per metre for automatic UVs
        self.groups = 0

    # ---- raw polygons -----------------------------------------------------

    def poly(self, pts, col, alpha=255, cols=None, alphas=None, uvs=None, group=None):
        n = len(pts)
        self.faces.append([[tuple(map(float, p)) for p in pts],
                           list(cols) if cols else [col] * n,
                           list(alphas) if alphas else [alpha] * n,
                           list(uvs) if uvs else None, group])
        return self

    def poly_out(self, pts, centre, col, cols=None, alphas=None):
        """Like poly(), but winds the face so it points away from `centre`."""
        n = _cross(_sub(pts[1], pts[0]), _sub(pts[2], pts[0]))
        mid = tuple(sum(p[i] for p in pts) / len(pts) for i in range(3))
        if _dot(n, _sub(mid, centre)) < 0:
            pts = list(reversed(pts))
            cols = list(reversed(cols)) if cols else None
            alphas = list(reversed(alphas)) if alphas else None
        return self.poly(pts, col, cols=cols, alphas=alphas)

    def quad(self, a, b, c, d, col, **kw):
        return self.poly([a, b, c, d], col, **kw)

    def tri(self, a, b, c, col, **kw):
        return self.poly([a, b, c], col, **kw)

    # ---- hard primitives ----------------------------------------------------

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
            self.quad((x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0), scale_col(col, 0.85))
        if 'X' not in skip:
            self.quad((x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1), scale_col(col, 0.94))
        if 'x' not in skip:
            self.quad((x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0), scale_col(col, 0.9))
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
            if r1 <= 1e-6:
                self.tri(ring0[i], ring0[j], ring1[i], col)
            elif r0 <= 1e-6:
                self.tri(ring0[i], ring1[j], ring1[i], col)
            else:
                self.quad(ring0[i], ring0[j], ring1[j], ring1[i], col)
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
            self.tri(eq[j], eq[i], up, top or col)
            self.tri(eq[i], eq[j], dn, scale_col(col, 0.7))
        return self

    # ---- rounded forms --------------------------------------------------------

    def loft(self, rings, n=8, cap0=False, cap1=True, sq=1.0, phase=0.0, uwrap=2.0, tw=32.0,
             smooth=True):
        """Skin a stack of cross-sections.

        rings: [(centre(x, y, z), (rx, rz), colour)], bottom to top. `sq` < 1
        squares the section off (superellipse). The texture wraps `uwrap`
        times around and runs along the surface at self.ppm texels per metre.
        A colour may be a function of the angle index i -> colour.
        """
        def col_at(c, i):
            return c(i % n) if callable(c) else c

        group = None
        if smooth:
            self.groups += 1
            group = self.groups

        sections, vs = [], []
        run = 0.0
        for k, (c, r, _col) in enumerate(rings):
            if k:
                pc, pr = rings[k - 1][0], rings[k - 1][1]
                run += math.sqrt((c[0] - pc[0]) ** 2 + (c[1] - pc[1]) ** 2 + (c[2] - pc[2]) ** 2 +
                                 ((r[0] + r[1]) / 2 - (pr[0] + pr[1]) / 2) ** 2)
            pts = []
            for i in range(n + 1):
                a = phase + 2 * math.pi * i / n
                s, co = math.sin(a), math.cos(a)
                if sq != 1.0:
                    s = math.copysign(abs(s) ** sq, s)
                    co = math.copysign(abs(co) ** sq, co)
                pts.append((c[0] + s * r[0], c[1], c[2] + co * r[1]))
            sections.append(pts)
            vs.append(-run * self.ppm)
        for k in range(len(rings) - 1):
            a, b = sections[k], sections[k + 1]
            ca, cb = rings[k][2], rings[k + 1][2]
            ra, rb = rings[k][1], rings[k + 1][1]
            for i in range(n):
                u0, u1 = i / n * uwrap * tw, (i + 1) / n * uwrap * tw
                a0, a1, b0, b1 = col_at(ca, i), col_at(ca, i + 1), col_at(cb, i), col_at(cb, i + 1)
                if max(rb) < 1e-6:
                    self.poly([a[i], a[i + 1], b[i]], a0, cols=[a0, a1, b0],
                              uvs=[(u0, vs[k]), (u1, vs[k]), ((u0 + u1) / 2, vs[k + 1])], group=group)
                elif max(ra) < 1e-6:
                    self.poly([a[i], b[i + 1], b[i]], a0, cols=[a0, b1, b0],
                              uvs=[((u0 + u1) / 2, vs[k]), (u1, vs[k + 1]), (u0, vs[k + 1])], group=group)
                else:
                    self.poly([a[i], a[i + 1], b[i + 1], b[i]], a0, cols=[a0, a1, b1, b0],
                              uvs=[(u0, vs[k]), (u1, vs[k]), (u1, vs[k + 1]), (u0, vs[k + 1])], group=group)
        if cap1 and max(rings[-1][1]) > 1e-6:
            self.poly(sections[-1][:n], col_at(rings[-1][2], 0),
                      cols=[col_at(rings[-1][2], i) for i in range(n)])
        if cap0 and max(rings[0][1]) > 1e-6:
            self.poly(list(reversed(sections[0][:n])), scale_col(col_at(rings[0][2], 0), 0.7))
        return self

    def ellipsoid(self, c, r, top, bottom=None, n=8, m=5, **kw):
        """Ellipsoid centred on c with radii r = (rx, ry, rz), shaded top to bottom."""
        bottom = bottom or scale_col(top, 0.72)
        rings = []
        for k in range(m + 1):
            a = -math.pi / 2 + math.pi * k / m
            w = math.cos(a)
            w = 0.0 if w < 1e-6 else w
            rings.append(((c[0], c[1] + math.sin(a) * r[1], c[2]), (r[0] * w, r[2] * w),
                          mix(bottom, top, k / m)))
        return self.loft(rings, n=n, cap0=False, cap1=False, **kw)

    def limb(self, length, r0, r1, col0, col1=None, n=6, squash=1.0, bulge=1.0, **kw):
        """A tapered limb hanging from the origin down to y = -length: radius r0
        at the top joint, r1 at the far end, closed to a rounded point at both
        ends. `bulge` swells the middle (muscle), `squash` scales the Z radius."""
        col1 = col1 or col0
        rm = (r0 + r1) * 0.5 * bulge
        rings = [((0, -length - r1 * 0.6, 0), (0, 0), col1),
                 ((0, -length, 0), (r1, r1 * squash), col1),
                 ((0, -length * 0.45, 0), (rm, rm * squash), mix(col0, col1, 0.5)),
                 ((0, 0, 0), (r0, r0 * squash), col0),
                 ((0, r0 * 0.6, 0), (0, 0), col0)]
        return self.loft(rings, n=n, cap0=False, cap1=False, **kw)

    def dome(self, c, r, top, rim=None, n=6, steps=2, **kw):
        """Upper half of an ellipsoid sitting on y = c[1] (pauldrons, barnacles)."""
        rim = rim or scale_col(top, 0.6)
        rings = []
        for k in range(steps + 1):
            a = math.pi / 2 * k / steps
            w = math.cos(a)
            w = 0.0 if w < 1e-6 else w
            rings.append(((c[0], c[1] + math.sin(a) * r[1], c[2]), (r[0] * w, r[2] * w),
                          mix(rim, top, k / steps)))
        return self.loft(rings, n=n, cap0=False, cap1=False, **kw)

    def spike(self, at, length, r, col, tip=None, rx=0.0, rz=0.0, n=4):
        """A cone rising from `at`, tilted by rx then rz degrees."""
        s = Mesh()
        s.loft([((0, 0, 0), (r, r), col), ((0, length, 0), (0, 0), tip or col)], n=n,
               cap0=False, cap1=False, smooth=False)
        return self.add(s.rot_x(rx).rot_z(rz).move(*at))

    # ---- transforms -----------------------------------------------------------

    def _map(self, fn):
        for f in self.faces:
            f[0] = [fn(p) for p in f[0]]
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
        self._map(lambda p: (p[0] * sx, p[1] * sy, p[2] * sz))
        if sx * sy * sz < 0:
            for f in self.faces:
                f[0].reverse(); f[1].reverse(); f[2].reverse()
                if f[3]:
                    f[3].reverse()
        return self

    def add(self, other):
        self.faces.extend([list(f[0]), list(f[1]), list(f[2]), list(f[3]) if f[3] else None,
                           f[4] + self.groups if f[4] else None] for f in other.faces)
        self.groups += other.groups
        return self

    def copy(self):
        m = Mesh(self.tex, self.ao, self.emissive, self.crease, self.ppm)
        return m.add(self)

    def mirrored_x(self):
        return self.copy().scale(-1, 1, 1)

    def tint(self, fn):
        """Recolour vertices: fn(point, colour) -> colour."""
        for f in self.faces:
            f[1] = [fn(p, c) for p, c in zip(f[0], f[1])]
        return self

    # ---- output -----------------------------------------------------------------

    def bounds_y(self):
        ys = [p[1] for f in self.faces for p in f[0]]
        return (min(ys), max(ys)) if ys else (0.0, 1.0)

    def triangles(self):
        """Yield triangles as three (pos, normal, rgba, uv) vertices; pos in
        model units, normal as a unit float vector."""
        y0, y1 = self.bounds_y()
        span = max(y1 - y0, 1e-6)
        cos_crease = math.cos(math.radians(self.crease))
        fnorm, by_pos = [], {}
        for fi, f in enumerate(self.faces):
            pts = f[0]
            n = (0.0, 0.0, 0.0)
            for i in range(1, len(pts) - 1):        # area-weighted, robust to slivers
                c = _cross(_sub(pts[i], pts[0]), _sub(pts[i + 1], pts[0]))
                n = (n[0] + c[0], n[1] + c[1], n[2] + c[2])
            fnorm.append((_norm(n), math.sqrt(_dot(n, n))))
            for p in pts:
                by_pos.setdefault((round(p[0], 4), round(p[1], 4), round(p[2], 4)), []).append(fi)
        for fi, (pts, cs, al, uvs, group) in enumerate(self.faces):
            fn = fnorm[fi][0]
            verts = []
            for vi, (p, c, a) in enumerate(zip(pts, cs, al)):
                acc = (0.0, 0.0, 0.0)
                for oj in by_pos[(round(p[0], 4), round(p[1], 4), round(p[2], 4))]:
                    on, area = fnorm[oj]
                    if (self.faces[oj][4] == group) if group else (_dot(on, fn) >= cos_crease):
                        acc = (acc[0] + on[0] * area, acc[1] + on[1] * area, acc[2] + on[2] * area)
                n = _norm(acc)
                shade = 1.0 if self.emissive else self.ao + (1.0 - self.ao) * ((p[1] - y0) / span)
                col = tuple(int(max(0, min(255, round(ch * shade)))) for ch in c) + (int(a),)
                if uvs:
                    uv = uvs[vi]
                else:                                # box-map by the face's dominant axis
                    ax = max(range(3), key=lambda k: abs(fn[k]))
                    uv = ((p[2], -p[1]) if ax == 0 else (p[0], p[2]) if ax == 1 else (p[0], -p[1]))
                    uv = (uv[0] * self.ppm, uv[1] * self.ppm)
                pos = tuple(int(round(v * UNITS_PER_M)) for v in p)
                st = tuple(max(-32768, min(32767, int(round(v * 32)))) for v in uv)
                nq = tuple(round(v, 3) for v in n)
                verts.append((pos, nq, col, st))
            for i in range(1, len(verts) - 1):
                yield (verts[0], verts[i], verts[i + 1])


def pack_normal(n):
    x = max(-16, min(15, int(round(n[0] * 15.5))))
    y = max(-32, min(31, int(round(n[1] * 31.5))))
    z = max(-16, min(15, int(round(n[2] * 15.5))))
    return ((x & 0x1F) << 11) | ((y & 0x3F) << 5) | (z & 0x1F)


def batch_mesh(mesh):
    """Split a mesh into batches of <= MAX_BATCH unique vertices.
    Returns [(verts, tris)], tris indexing into that batch's verts; each vert
    is (pos, packed_normal, rgba, st)."""
    batches = []
    verts, index, tris = [], {}, []
    for tri in mesh.triangles():
        tri = tuple((v[0], pack_normal(v[1]), v[2], v[3]) for v in tri)
        if len({v[0] for v in tri}) < 3:            # degenerate after quantisation
            continue
        new = [k for k in dict.fromkeys(tri) if k not in index]
        if len(verts) + len(new) > MAX_BATCH:
            batches.append((verts, tris))
            verts, index, tris = [], {}, []
        ids = []
        for k in tri:
            if k not in index:
                index[k] = len(verts)
                verts.append(k)
            ids.append(index[k])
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
         'typedef struct { const MeshBatch *batches; uint8_t batch_count, emissive, tex;',
         '                 uint16_t tri_count, radius; } MeshDef;   // radius: furthest vertex from the origin, mesh units',
         'typedef struct { uint8_t mesh; int8_t parent; float pivot[3]; } RigPart;', '',
         'enum {']
    for t in TEXTURES:
        h.append('  MTEX_%s,' % t.upper())
    h += ['  MTEX_COUNT', '};', 'extern const char *const MTEX_FILES[MTEX_COUNT];', '', 'enum {']
    for name, _ in meshes:
        h.append('  MESH_%s,' % name)
    h += ['  MESH_COUNT', '};', '', 'extern const MeshDef MESH_DEFS[MESH_COUNT];', '']

    c = ['// Generated by tools/gen_meshes.py - do not edit.', '#include "meshes.h"', '',
         'const char *const MTEX_FILES[MTEX_COUNT] = {']
    c += ['  "rom:/tx_%s.sprite",' % t for t in TEXTURES]
    c += ['};', '']
    defs = []
    total_tris = total_verts = 0
    report = []
    for name, mesh in meshes:
        batches = batch_mesh(mesh)
        rows = []
        tri_total = vert_total = 0
        reach = 0.0
        for bi, (verts, tris) in enumerate(batches):
            vs = list(verts)
            reach = max([reach] + [math.sqrt(sum(k * k for k in v[0])) for v in vs])
            if len(vs) % 2:
                vs.append(vs[-1])
            c.append('static const T3DVertPacked %s_v%d[] = {' % (name.lower(), bi))
            for i in range(0, len(vs), 2):
                a, b = vs[i], vs[i + 1]
                c.append('  {{%d,%d,%d},0x%04X,{%d,%d,%d},0x%04X,0x%02X%02X%02X%02X,0x%02X%02X%02X%02X,{%d,%d},{%d,%d}},'
                         % (a[0] + (a[1],) + b[0] + (b[1],) + a[2] + b[2] + a[3] + b[3]))
            c.append('};')
            c.append('static const uint8_t %s_t%d[] = {%s};'
                     % (name.lower(), bi, ','.join('%d,%d,%d' % t for t in tris)))
            rows.append('{%s_v%d, %s_t%d, %d, %d}' % (name.lower(), bi, name.lower(), bi,
                                                       len(verts), len(tris)))
            tri_total += len(tris)
            vert_total += len(verts)
        total_tris += tri_total
        total_verts += vert_total
        report.append((name, tri_total, vert_total))
        c.append('static const MeshBatch %s_b[] = {%s};' % (name.lower(), ', '.join(rows)))
        c.append('')
        defs.append('  {%s_b, %d, %d, MTEX_%s, %d, %d},' % (name.lower(), len(batches),
                                                           1 if mesh.emissive else 0, mesh.tex.upper(), tri_total,
                                                           math.ceil(reach)))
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
            assert pi < names.index(part), 'parent must come before child: ' + part
            c.append('  {MESH_%s, %d, {%.4ff, %.4ff, %.4ff}},'
                     % (mesh_name, pi, pivot[0], pivot[1], pivot[2]))
        c.append('};')
        c.append('')

    h.append('#endif')
    with open(out_c, 'w') as f:
        f.write('\n'.join(c) + '\n')
    with open(out_h, 'w') as f:
        f.write('\n'.join(h) + '\n')
    return report, total_tris, total_verts
