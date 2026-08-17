#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later
#
# This file is part of Warzone 2100.
# Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)
#
# Warzone 2100 is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# Additional terms under Section 7 of the GNU General Public License
# version 3 apply to this file: version 1.0 of the Warzone 2100
# additional terms, or (at your option) any later version, as published
# by the Warzone 2100 Project. They are provided in COPYING.SECTION7 in
# the top-level directory of the source distribution. This notice must
# be kept intact.
#
# Warzone 2100 is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with Warzone 2100. If not, see <https://www.gnu.org/licenses/>.
"""
Generates the Design Bay's occasion models (data/base/menuscene/models/*.pie) and their shared texture page
(data/base/texpages/page-190-menu-occasions.png) from primitives.

The models are small on purpose: between the classic models (tens of polygons) and the HQ ones, roughly 50-300
triangles, flat colour swatches on one 512x512 page, plus a few painted details (a pumpkin's face, a gift's ribbon,
a lantern's ribs, an egg's bands). Organic shapes carry smooth normals (a NORMALS block); boxy ones are flat.

    python3 tools/menuscene/occasion_models.py [--out data/base]

Requires Pillow. Re-running it rewrites every output (they are generated files: edit this script, not them).
"""

import argparse
import math
import os

from PIL import Image, ImageDraw

PAGE_NAME = "page-190-menu-occasions.png"
PAGE = 512
CELL = 32  # swatch cells: 16 x 16 in the top half of the page

# ---------------------------------------------------------------------------------------------------------------
# The texture page

SWATCHES = {
    # name: (column, row, sRGB)
    "white": (0, 0, (236, 236, 230)),
    "black": (1, 0, (18, 18, 20)),
    "duck": (2, 0, (250, 206, 38)),
    "duckDark": (3, 0, (226, 168, 24)),
    "beak": (4, 0, (240, 120, 26)),
    "antler": (5, 0, (122, 84, 52)),
    "antlerTip": (6, 0, (176, 140, 100)),
    "nose": (7, 0, (214, 26, 30)),
    "giftRed": (8, 0, (190, 28, 40)),
    "gold": (9, 0, (232, 182, 70)),
    "pumpkin": (10, 0, (226, 112, 22)),
    "stem": (11, 0, (86, 104, 40)),
    "lanternRed": (12, 0, (208, 32, 30)),
    "heart": (13, 0, (232, 52, 92)),
    "heartPink": (14, 0, (250, 140, 170)),
    "rabbit": (15, 0, (168, 150, 132)),
    "rabbitLight": (0, 1, (226, 218, 206)),
    "rabbitPink": (1, 1, (226, 150, 160)),
    "clay": (2, 1, (150, 82, 46)),
    "clayDark": (3, 1, (110, 56, 32)),
    "flame": (4, 1, (255, 236, 160)),
    "flameCore": (5, 1, (255, 252, 230)),
    "oil": (6, 1, (60, 40, 20)),
    "grey": (7, 1, (120, 124, 130)),
}

# Painted regions (x0, y0, x1, y1) in pixels
REGION_PUMPKIN_FACE = (0, 256, 128, 384)
REGION_GIFT = (128, 256, 256, 384)
REGION_LANTERN = (256, 256, 384, 384)
REGION_EGGS = [(384 + i * 40, 256, 384 + i * 40 + 32, 512) for i in range(3)]
REGION_PUMPKIN_RIBS = (0, 384, 128, 512)


def swatch_uv(name):
    col, row, _ = SWATCHES[name]
    return ((col + 0.5) * CELL / PAGE, (row + 0.5) * CELL / PAGE)


def region_uv(region, u, v):
    """u, v in 0..1 inside a painted region"""
    x0, y0, x1, y1 = region
    # (half a texel in from the edges)
    return ((x0 + 0.5 + u * (x1 - x0 - 1)) / PAGE, (y0 + 0.5 + v * (y1 - y0 - 1)) / PAGE)


def make_page(path):
    img = Image.new("RGB", (PAGE, PAGE), (128, 128, 128))
    d = ImageDraw.Draw(img)
    for name, (col, row, rgb) in SWATCHES.items():
        d.rectangle([col * CELL, row * CELL, col * CELL + CELL - 1, row * CELL + CELL - 1], fill=rgb)

    # The pumpkin's face: orange skin, a carved face (bright: it glows - the shader's bright-texel mask)
    x0, y0, x1, y1 = REGION_PUMPKIN_FACE
    d.rectangle([x0, y0, x1 - 1, y1 - 1], fill=SWATCHES["pumpkin"][2])
    glow = (255, 214, 96)
    w = x1 - x0
    def P(px, py):
        return (x0 + px * w, y0 + py * w)
    # eyes (triangles), nose, a toothy grin
    d.polygon([P(0.22, 0.42), P(0.40, 0.42), P(0.31, 0.27)], fill=glow)
    d.polygon([P(0.60, 0.42), P(0.78, 0.42), P(0.69, 0.27)], fill=glow)
    d.polygon([P(0.45, 0.55), P(0.55, 0.55), P(0.50, 0.47)], fill=glow)
    grin = [P(0.18, 0.60), P(0.30, 0.66), P(0.36, 0.62), P(0.42, 0.68), P(0.50, 0.64), P(0.58, 0.68), P(0.64, 0.62),
            P(0.70, 0.66), P(0.82, 0.60), P(0.74, 0.76), P(0.60, 0.81), P(0.50, 0.79), P(0.40, 0.81), P(0.26, 0.76)]
    d.polygon(grin, fill=glow)

    # Pumpkin skin with darker grooves (u around, v down)
    x0, y0, x1, y1 = REGION_PUMPKIN_RIBS
    base = SWATCHES["pumpkin"][2]
    for x in range(x0, x1):
        t = (x - x0) / (x1 - x0)
        groove = abs(math.cos(t * math.pi * 8))  # 8 ribs
        k = 0.72 + 0.28 * (groove ** 0.35)
        d.line([(x, y0), (x, y1 - 1)], fill=tuple(int(c * k) for c in base))

    # A gift's face: red paper, a gold ribbon across the middle both ways
    x0, y0, x1, y1 = REGION_GIFT
    d.rectangle([x0, y0, x1 - 1, y1 - 1], fill=SWATCHES["giftRed"][2])
    band = (x1 - x0) * 0.16
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    d.rectangle([cx - band / 2, y0, cx + band / 2, y1 - 1], fill=SWATCHES["gold"][2])
    d.rectangle([x0, cy - band / 2, x1 - 1, cy + band / 2], fill=SWATCHES["gold"][2])
    for i in range(0, x1 - x0, 16):  # a faint pattern in the paper
        d.ellipse([x0 + i + 4, y0 + (i * 7) % 96 + 8, x0 + i + 8, y0 + (i * 7) % 96 + 12], fill=(214, 60, 66))

    # A paper lantern: red, gold ribs (u around), darker towards its caps (v)
    x0, y0, x1, y1 = REGION_LANTERN
    red = SWATCHES["lanternRed"][2]
    for y in range(y0, y1):
        v = (y - y0) / (y1 - y0)
        k = 0.65 + 0.35 * math.sin(v * math.pi)
        d.line([(x0, y), (x1 - 1, y)], fill=tuple(int(c * k) for c in red))
    for i in range(8):
        x = x0 + (i + 0.5) * (x1 - x0) / 8
        d.line([(x, y0), (x, y1 - 1)], fill=SWATCHES["gold"][2], width=3)

    # Painted eggs: bands down each strip
    colourways = [
        [(120, 190, 240), (250, 250, 240), (240, 120, 160), (250, 250, 240), (120, 190, 240)],
        [(250, 210, 80), (110, 200, 120), (250, 210, 80), (200, 120, 230), (250, 210, 80)],
        [(240, 140, 90), (250, 240, 220), (90, 160, 220), (250, 240, 220), (240, 140, 90)],
    ]
    for (x0, y0, x1, y1), bands in zip(REGION_EGGS, colourways):
        n = len(bands)
        for y in range(y0, y1):
            v = (y - y0) / (y1 - y0)
            i = min(n - 1, int(v * n))
            d.line([(x0, y), (x1 - 1, y)], fill=bands[i])
        # zig-zag trim between bands
        for b in range(1, n):
            yb = y0 + b * (y1 - y0) / n
            for x in range(x0, x1, 8):
                d.polygon([(x, yb), (x + 4, yb - 5), (x + 8, yb)], fill=bands[b - 1])
    img.save(path)


# ---------------------------------------------------------------------------------------------------------------
# Meshes

def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def add(a, b): return (a[0] + b[0], a[1] + b[1], a[2] + b[2])
def mul(a, k): return (a[0] * k, a[1] * k, a[2] * k)
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def norm(a):
    l = math.sqrt(dot(a, a)) or 1.0
    return (a[0] / l, a[1] / l, a[2] / l)


class Mesh:
    """Triangles with per-corner uv and normal. Model space: x right, y up, the front is -z."""

    def __init__(self):
        self.points = []
        self.tris = []  # (i, j, k, (uv, uv, uv), (n, n, n))
        self.connectors = []

    def point(self, p):
        self.points.append(tuple(round(c, 3) for c in p))
        return len(self.points) - 1

    def tri(self, i, j, k, uvs, normals=None, outward=None):
        """normals: per corner (smooth); None: flat. `outward`: the side the face should face (else its normals')"""
        a, b, c = self.points[i], self.points[j], self.points[k]
        n = cross(sub(b, a), sub(c, a))
        if dot(n, n) < 1e-12:
            return
        want = outward
        if want is None and normals is not None:
            want = add(add(normals[0], normals[1]), normals[2])
        if want is not None and dot(n, want) < 0:
            # (wound the other way)
            j, k = k, j
            uvs = (uvs[0], uvs[2], uvs[1])
            if normals is not None:
                normals = (normals[0], normals[2], normals[1])
            n = mul(n, -1)
        if normals is None:
            f = norm(n)
            normals = (f, f, f)
        self.tris.append((i, j, k, uvs, normals))

    def merge(self, other, transform=None):
        base = len(self.points)
        for p in other.points:
            self.points.append(transform(p) if transform else p)
        for (i, j, k, uvs, ns) in other.tris:
            if transform:
                # (rotations and uniform scales only: normals by the same rotation)
                o = transform((0.0, 0.0, 0.0))
                ns = tuple(norm(sub(transform(n), o)) for n in ns)
            self.tris.append((i + base, j + base, k + base, uvs, ns))
        for c in other.connectors:
            self.connectors.append(transform(c) if transform else c)

    def write(self, path, comment):
        lines = ["PIE 3", "TYPE 200", "TEXTURE 0 %s 0 0" % PAGE_NAME, "LEVELS 1", "LEVEL 1",
                 "POINTS %d" % len(self.points)]
        lines += ["\t%g %g %g" % p for p in self.points]
        lines.append("NORMALS %d" % len(self.tris))
        for t in self.tris:
            lines.append("\t" + " ".join("%.4f %.4f %.4f" % n for n in t[4]))
        lines.append("POLYGONS %d" % len(self.tris))
        for (i, j, k, uvs, _) in self.tris:
            lines.append("\t200 3 %d %d %d %s" % (i, j, k, " ".join("%.5f %.5f" % uv for uv in uvs)))
        if self.connectors:
            lines.append("CONNECTORS %d" % len(self.connectors))
            # (stored in the game's axis order: x, y forward, z up, as whole numbers: the game reads a connector's
            # values all as whole numbers or all with a fraction, and keeps only the whole part)
            lines += ["\t%d %d %d" % tuple(round(v) for v in (c[0], c[2], c[1])) for c in self.connectors]
        with open(path, "w", newline="\n") as f:
            f.write("\n".join(lines) + "\n")
        print("%-28s %4d triangles  %s" % (os.path.basename(path), len(self.tris), comment))


def translate(t):
    return lambda p: add(p, t)


def compose(*fs):
    def g(p):
        for f in reversed(fs):
            p = f(p)
        return p
    return g


def rot_y(deg):
    c, s = math.cos(math.radians(deg)), math.sin(math.radians(deg))
    return lambda p: (c * p[0] + s * p[2], p[1], -s * p[0] + c * p[2])


def rot_x(deg):
    c, s = math.cos(math.radians(deg)), math.sin(math.radians(deg))
    return lambda p: (p[0], c * p[1] - s * p[2], s * p[1] + c * p[2])


def rot_z(deg):
    c, s = math.cos(math.radians(deg)), math.sin(math.radians(deg))
    return lambda p: (c * p[0] - s * p[1], s * p[0] + c * p[1], p[2])


def scale(k):
    return lambda p: mul(p, k)


def lathe(profile, segments, uv=None, radius_fn=None, smooth=True):
    """A surface of revolution around y. profile: [(r, y)] from bottom to top. uv(theta01, v01, point, normal)
    gives a corner's uv (else a swatch from `uv` as a name). radius_fn(theta, y) scales the radius (ribs)."""
    m = Mesh()
    rings = []
    n = len(profile)
    for pi, (r, y) in enumerate(profile):
        ring = []
        for s in range(segments + 1):
            th = 2 * math.pi * s / segments
            k = radius_fn(th, y) if radius_fn else 1.0
            ring.append((r * k * math.sin(th), y, -r * k * math.cos(th)))
        rings.append(ring)
    # Smooth normals from the neighboring points
    def normal_at(pi, s):
        p = rings[pi][s]
        up = rings[min(pi + 1, n - 1)][s]
        dn = rings[max(pi - 1, 0)][s]
        right = rings[pi][(s + 1) % segments]
        left = rings[pi][(s - 1) % segments]
        t1 = sub(up, dn)
        t2 = sub(right, left)
        nn = cross(t1, t2)
        if dot(nn, nn) < 1e-9:
            return (0.0, 1.0 if pi == n - 1 else -1.0, 0.0)
        nn = norm(nn)
        # outward (away from the axis), or up/down at the poles
        radial = (p[0], 0.0, p[2])
        if dot(radial, radial) > 1e-6 and dot(nn, radial) < 0:
            nn = mul(nn, -1)
        return nn
    idx = [[m.point(p) for p in ring] for ring in rings]
    normals = [[normal_at(pi, s % segments) for s in range(segments + 1)] for pi in range(n)]
    for pi in range(n - 1):
        for s in range(segments):
            corners = [(pi, s), (pi, s + 1), (pi + 1, s + 1), (pi + 1, s)]
            def corner_uv(c):
                p = rings[c[0]][c[1]]
                if callable(uv):
                    return uv(c[1] / segments, c[0] / (n - 1), p, normals[c[0]][c[1]])
                return swatch_uv(uv)
            for tri in ((0, 1, 2), (0, 2, 3)):
                cs = [corners[t] for t in tri]
                pts = [idx[c[0]][c[1]] for c in cs]
                ns = tuple(normals[c[0]][c[1]] for c in cs) if smooth else None
                mid = mul(add(add(rings[cs[0][0]][cs[0][1]], rings[cs[1][0]][cs[1][1]]), rings[cs[2][0]][cs[2][1]]), 1 / 3)
                out = (mid[0], 0.0, mid[2])
                if dot(out, out) < 1e-6:
                    out = (0.0, mid[1] - profile[n // 2][1], 0.0)
                m.tri(pts[0], pts[1], pts[2], tuple(corner_uv(c) for c in cs), ns, outward=ns and None or out)
    return m


def ellipsoid(radii, segments=10, rings=6, uv="white", smooth=True):
    rx, ry, rz = radii
    profile = [(math.sin(math.pi * i / rings), -math.cos(math.pi * i / rings)) for i in range(rings + 1)]
    m = lathe([(r, y) for r, y in profile], segments, uv, smooth=smooth)
    m.points = [(p[0] * rx, p[1] * ry, p[2] * rz) for p in m.points]
    # (normals of a scaled sphere: divide by the radii)
    m.tris = [(i, j, k, uvs, tuple(norm((n[0] / rx, n[1] / ry, n[2] / rz)) for n in ns)) for (i, j, k, uvs, ns) in m.tris]
    return m


def box(size, uv_face):
    """uv_face(face, u, v) -> uv; faces: 0..5. Flat shaded."""
    sx, sy, sz = (s / 2 for s in size)
    m = Mesh()
    faces = [
        ((0, 0, -1), (1, 0, 0), (0, 1, 0)),  # front (-z)
        ((0, 0, 1), (-1, 0, 0), (0, 1, 0)),  # back
        ((1, 0, 0), (0, 0, 1), (0, 1, 0)),   # right
        ((-1, 0, 0), (0, 0, -1), (0, 1, 0)), # left
        ((0, 1, 0), (1, 0, 0), (0, 0, 1)),   # top
        ((0, -1, 0), (1, 0, 0), (0, 0, -1)), # bottom
    ]
    for fi, (n, u, v) in enumerate(faces):
        c = (n[0] * sx, n[1] * sy, n[2] * sz)
        hu = abs(u[0]) * sx + abs(u[1]) * sy + abs(u[2]) * sz
        hv = abs(v[0]) * sx + abs(v[1]) * sy + abs(v[2]) * sz
        corners = []
        for (a, b) in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            p = add(add(c, mul(u, a * hu)), mul(v, b * hv))
            corners.append((m.point(p), uv_face(fi, (a + 1) / 2, 1 - (b + 1) / 2)))
        for tri in ((0, 1, 2), (0, 2, 3)):
            m.tri(corners[tri[0]][0], corners[tri[1]][0], corners[tri[2]][0],
                  (corners[tri[0]][1], corners[tri[1]][1], corners[tri[2]][1]), None, outward=n)
    return m


def tube(path, radii, segments, uv, cap=True):
    """A tube along a polyline (antlers), radius per point; smooth"""
    m = Mesh()
    rings = []
    for i, p in enumerate(path):
        d = norm(sub(path[min(i + 1, len(path) - 1)], path[max(i - 1, 0)]))
        a = norm(cross(d, (0.0, 0.0, 1.0) if abs(d[2]) < 0.9 else (1.0, 0.0, 0.0)))
        b = cross(d, a)
        ring = []
        for s in range(segments):
            th = 2 * math.pi * s / segments
            nrm = add(mul(a, math.cos(th)), mul(b, math.sin(th)))
            ring.append((m.point(add(p, mul(nrm, radii[i]))), nrm))
        rings.append(ring)
    for i in range(len(path) - 1):
        for s in range(segments):
            c = [rings[i][s], rings[i][(s + 1) % segments], rings[i + 1][(s + 1) % segments], rings[i + 1][s]]
            for tri in ((0, 1, 2), (0, 2, 3)):
                cs = [c[t] for t in tri]
                m.tri(cs[0][0], cs[1][0], cs[2][0], (swatch_uv(uv),) * 3, tuple(x[1] for x in cs))
    if cap:
        tip = m.point(add(path[-1], mul(norm(sub(path[-1], path[-2])), radii[-1])))
        d = norm(sub(path[-1], path[-2]))
        for s in range(segments):
            c0, c1 = rings[-1][s], rings[-1][(s + 1) % segments]
            m.tri(c0[0], c1[0], tip, (swatch_uv(uv),) * 3, (c0[1], c1[1], d))
    return m


def loft(path, sizes, segments, uv):
    """A tube along a polyline with elliptical sections: sizes per point (half width along x, half thickness);
    smooth, its end capped to a point"""
    m = Mesh()
    rings = []
    for i, p in enumerate(path):
        d = norm(sub(path[min(i + 1, len(path) - 1)], path[max(i - 1, 0)]))
        a = (1.0, 0.0, 0.0)
        b = norm(cross(d, a))
        w, h = sizes[i]
        ring = []
        for s in range(segments):
            th = 2 * math.pi * s / segments
            pt = add(p, add(mul(a, w * math.cos(th)), mul(b, h * math.sin(th))))
            nrm = norm(add(mul(a, math.cos(th) / w), mul(b, math.sin(th) / h)))
            ring.append((m.point(pt), nrm))
        rings.append(ring)
    for i in range(len(path) - 1):
        for s in range(segments):
            c = [rings[i][s], rings[i][(s + 1) % segments], rings[i + 1][(s + 1) % segments], rings[i + 1][s]]
            for tri in ((0, 1, 2), (0, 2, 3)):
                cs = [c[t] for t in tri]
                m.tri(cs[0][0], cs[1][0], cs[2][0], (swatch_uv(uv),) * 3, tuple(x[1] for x in cs))
    d = norm(sub(path[-1], path[-2]))
    tip = m.point(add(path[-1], mul(d, min(sizes[-1]))))
    for s in range(segments):
        c0, c1 = rings[-1][s], rings[-1][(s + 1) % segments]
        m.tri(c0[0], c1[0], tip, (swatch_uv(uv),) * 3, (c0[1], c1[1], d))
    return m


def extrude(outline, depth, uv_front, uv_side, smooth_side=True):
    """A star-shaped outline (x, y) around (0, 0), extruded along z (centered)"""
    m = Mesh()
    hz = depth / 2
    n = len(outline)
    for side, z in ((-1, -hz), (1, hz)):
        c = m.point((0.0, 0.0, z))
        ring = [m.point((x, y, z)) for (x, y) in outline]
        for i in range(n):
            m.tri(c, ring[i], ring[(i + 1) % n], (swatch_uv(uv_front),) * 3, None, outward=(0, 0, side))
    for i in range(n):
        a, b = outline[i], outline[(i + 1) % n]
        e = norm((b[1] - a[1], -(b[0] - a[0]), 0.0))
        def vnormal(k):
            p, q = outline[(k - 1) % n], outline[(k + 1) % n]
            return norm((q[1] - p[1], -(q[0] - p[0]), 0.0))
        na, nb = (vnormal(i), vnormal(i + 1)) if smooth_side else (e, e)
        # (outlines wound either way: face away from the center)
        if dot(na, (a[0], a[1], 0.0)) < 0:
            na, nb = mul(na, -1), mul(nb, -1)
        p0 = m.point((a[0], a[1], -hz)); p1 = m.point((b[0], b[1], -hz))
        p2 = m.point((b[0], b[1], hz)); p3 = m.point((a[0], a[1], hz))
        uvs = (swatch_uv(uv_side),) * 3
        m.tri(p0, p1, p2, uvs, (na, nb, nb))
        m.tri(p0, p2, p3, uvs, (na, nb, na))
    return m


# ---------------------------------------------------------------------------------------------------------------
# The models

def antler(side):
    """One antler (side -1: the left, sweeping out to -x), its base at the origin"""
    m = Mesh()
    beam = [(0, 0, 0), (side * 2, 6, 1.5), (side * 5, 12, 3), (side * 7, 17, 5), (side * 7.5, 22, 7.5)]
    m.merge(tube(beam, [1.7, 1.5, 1.25, 1.0, 0.7], 6, "antler"))
    for (t, length, lean) in ((1, 6, 0.5), (2, 6.5, -0.2), (3, 5, 0.3)):
        p = beam[t]
        tip = add(p, (side * length * 0.35, length * 0.9, -length * lean))
        m.merge(tube([p, mul(add(p, tip), 0.5), tip], [1.0, 0.8, 0.5], 5, "antlerTip"))
    # (a little below the origin too: it sits into a sloping top)
    m.merge(tube([(0, -2.5, 0), (0, 0, 0)], [1.8, 1.7], 6, "antler", cap=False))
    return m


def nose():
    m = ellipsoid((4.2, 4.0, 4.2), segments=9, rings=5, uv="nose")
    # (the origin at its back: it sits on the body's front)
    return_mesh = Mesh()
    return_mesh.merge(m, translate((0, 0, -3.2)))
    return return_mesh


def gift():
    W, H = 34.0, 26.0
    def face_uv(face, u, v):
        return region_uv(REGION_GIFT, u, v)
    m = Mesh()
    m.merge(box((W, H, W), face_uv), translate((0, H / 2, 0)))
    # the lid's lip
    lid = box((W + 2, 4, W + 2), face_uv)
    m.merge(lid, translate((0, H - 1, 0)))
    # a bow: two loops and a knot
    for side in (-1, 1):
        loop = ellipsoid((6, 4, 2.4), segments=8, rings=5, uv="gold")
        m.merge(loop, compose(translate((side * 5.5, H + 4.5, 0)), rot_z(side * -28)))
    m.merge(ellipsoid((2.6, 2.4, 2.6), segments=8, rings=4, uv="gold"), translate((0, H + 2.6, 0)))
    for side in (-1, 1):
        tail = box((3, 0.8, 9), lambda f, u, v: swatch_uv("gold"))
        m.merge(tail, compose(translate((side * 3, H + 1.6, -6)), rot_y(side * 25)))
    return m


def duck():
    m = Mesh()
    # the body: a long ellipsoid, flattened under, its tail swept up at the back (+z)
    body = ellipsoid((21, 15, 30), segments=10, rings=6, uv="duck")
    body.points = [(p[0], p[1] + max(0.0, p[2] - 12) * 0.45 * (1 if p[1] > -4 else 0.3), p[2]) for p in body.points]
    m.merge(body, translate((0, 16, 4)))
    # the tail: the body's own yellow, rising out of its back to a flattened, upturned point
    m.merge(loft([(0, 21, 16), (0, 25, 25), (0, 28.5, 31.5), (0, 32, 35.8), (0, 35.2, 38.2), (0, 37.4, 39.2)],
                 [(13, 9), (12, 7.5), (9, 5.5), (5.5, 3.6), (2.6, 1.8), (0.6, 0.5)], 10, "duck"))
    # wings
    for side in (-1, 1):
        m.merge(ellipsoid((3.5, 9, 17), segments=6, rings=4, uv="duckDark"), compose(translate((side * 19, 19, 8)), rot_x(-12)))
    # the head, sunk into the front of the body (the beak and eyes are placed from it)
    head = (0, 37, -15.5)
    m.merge(ellipsoid((13, 13, 13), segments=10, rings=6, uv="duck"), translate(head))
    # the beak: a flattened, rounded wedge
    m.merge(ellipsoid((7, 3.2, 9), segments=7, rings=4, uv="beak"), translate(add(head, (0, -3.5, -14))))
    # eyes
    for side in (-1, 1):
        m.merge(ellipsoid((2.2, 2.6, 1.6), segments=4, rings=3, uv="black"), translate(add(head, (side * 7.5, 4, -10))))
    # Connector 0: on top of the head (the turret sits there)
    m.connectors.append(add(head, (0, 12.5, 2)))
    return m


def pumpkin():
    R, H = 17.0, 25.0
    profile = []
    rings = 9
    for i in range(rings + 1):
        a = math.pi * i / rings
        r = math.sin(a) * R
        y = H / 2 - math.cos(a) * H / 2
        # (dimpled top and bottom)
        if i == 0 or i == rings:
            r = 0.0
        profile.append((r, y))
    profile[0] = (0.0, 2.0)
    profile[-1] = (0.0, H - 2.5)
    ribs = lambda th, y: 0.9 + 0.1 * abs(math.cos(th * 4))
    def uv(t, v, p, n):
        # the face, carved in the front (-z), and the ribbed skin elsewhere
        if n[2] < -0.35 and 5 < p[1] < H - 4 and abs(p[0]) < R * 0.85:
            return region_uv(REGION_PUMPKIN_FACE, 0.5 + p[0] / (2 * R * 0.95), 1 - (p[1] - 1) / (H - 1))
        return region_uv(REGION_PUMPKIN_RIBS, t, v)
    m = lathe(profile, 16, uv, radius_fn=ribs)
    # (per-triangle: a triangle is face or skin, never half)
    fixed = []
    for (i, j, k, uvs, ns) in m.tris:
        face_corners = [u for u in uvs if REGION_PUMPKIN_FACE[1] / PAGE <= u[1] < REGION_PUMPKIN_FACE[3] / PAGE and u[0] < REGION_PUMPKIN_FACE[2] / PAGE]
        if 0 < len(face_corners) < 3:
            pts = [m.points[x] for x in (i, j, k)]
            uvs = tuple(region_uv(REGION_PUMPKIN_FACE, 0.5 + p[0] / (2 * R * 0.95), 1 - (p[1] - 1) / (H - 1)) for p in pts)
        fixed.append((i, j, k, uvs, ns))
    m.tris = fixed
    # the stem
    m.merge(tube([(0, H - 3, 0), (0.6, H + 1.5, 0.4), (1.8, H + 4.5, 1.2)], [2.4, 1.9, 1.5], 6, "stem"))
    return m


def lantern():
    profile = [(0.0, -13.5), (5.5, -13.5), (6.5, -12.0)]
    for i in range(1, 8):
        a = math.pi * i / 8
        profile.append((6.5 + 6.0 * math.sin(a), -12.0 + 24.0 * i / 8))
    profile += [(6.5, 12.0), (5.5, 13.5), (0.0, 13.5)]
    def uv(t, v, p, n):
        if abs(p[1]) > 12.2:
            return swatch_uv("gold")
        return region_uv(REGION_LANTERN, t, (p[1] + 12) / 24)
    m = lathe(profile, 12, uv)
    # a tassel below and a loop above
    m.merge(tube([(0, -13.5, 0), (0, -17, 0), (0, -21, 0)], [0.9, 1.4, 0.4], 5, "gold"))
    m.merge(tube([(0, 13.5, 0), (0, 16, 0)], [0.6, 0.5], 4, "gold"))
    return m


def heart():
    outline = []
    n = 28
    for i in range(n):
        t = 2 * math.pi * i / n
        x = 16 * math.sin(t) ** 3
        y = 13 * math.cos(t) - 5 * math.cos(2 * t) - 2 * math.cos(3 * t) - math.cos(4 * t)
        outline.append((x * 0.42, (y + 2.5) * 0.42))
    m = extrude(outline, 4.0, "heart", "heartPink")
    return m


def egg(colourway):
    profile = []
    rings = 7
    for i in range(rings + 1):
        a = math.pi * i / rings
        y = 7.0 - 7.0 * math.cos(a)
        r = math.sin(a) * 5.0 * (1.0 - 0.18 * (y / 14.0))
        profile.append((r, y))
    region = REGION_EGGS[colourway]
    m = lathe(profile, 10, lambda t, v, p, n: region_uv(region, 0.25 + 0.5 * abs(math.sin(t * math.pi)), 1 - v))
    return m


def rabbit():
    m = Mesh()
    # sitting: a pear-shaped body, haunches, head, ears, tail
    m.merge(ellipsoid((9, 10, 11), segments=8, rings=5, uv="rabbit"), translate((0, 10, 2)))
    for side in (-1, 1):
        m.merge(ellipsoid((4.5, 6.5, 9), segments=5, rings=4, uv="rabbit"), translate((side * 6.5, 6, 4)))
        m.merge(ellipsoid((2.6, 1.8, 5), segments=4, rings=3, uv="rabbitLight"), translate((side * 5, 1.6, -6)))
    head = (0, 22, -6)
    m.merge(ellipsoid((6.5, 6.2, 7), segments=8, rings=5, uv="rabbit"), translate(head))
    m.merge(ellipsoid((3.2, 2.6, 2.2), segments=4, rings=3, uv="rabbitLight"), translate((0, 20, -12)))
    m.merge(ellipsoid((0.9, 0.7, 0.6), segments=4, rings=2, uv="rabbitPink"), translate((0, 21.8, -13.4)))
    for side in (-1, 1):
        m.merge(ellipsoid((1.3, 1.5, 1.0), segments=4, rings=2, uv="black"), translate((side * 4, 24, -11)))
        ear = ellipsoid((2.6, 9, 1.4), segments=5, rings=4, uv="rabbit")
        m.merge(ear, compose(translate((side * 3, 33, -4)), rot_z(side * -14), rot_x(12)))
        inner = ellipsoid((1.5, 7, 0.6), segments=4, rings=2, uv="rabbitPink")
        m.merge(inner, compose(translate((side * 3, 33, -5.1)), rot_z(side * -14), rot_x(12)))
    m.merge(ellipsoid((3.4, 3.4, 3.4), segments=5, rings=3, uv="rabbitLight"), translate((0, 6, 13)))
    return m


def diya():
    # a shallow clay bowl, pinched into a spout at the front, with a flame
    profile = [(0.0, 0.0), (3.5, 0.0), (5.5, 1.2), (6.5, 3.0), (6.2, 3.8), (5.2, 3.2), (0.0, 2.4)]
    spout = lambda th, y: 1.0 + 0.35 * max(0.0, math.cos(th)) ** 6  # (theta 0 = the front, -z)
    def uv(t, v, p, n):
        return swatch_uv("oil") if (v > 0.8 and n[1] > 0.5) else swatch_uv("clay" if p[1] > 1.0 else "clayDark")
    m = lathe(profile, 14, uv, radius_fn=spout)
    # the flame, on the spout
    flame = [(0.0, 0.0), (1.1, 0.8), (1.3, 2.2), (0.9, 3.8), (0.0, 6.0)]
    f = lathe(flame, 8, "flame")
    m.merge(f, translate((0, 3.2, -6.4)))
    m.merge(ellipsoid((0.5, 1.2, 0.5), segments=6, rings=4, uv="flameCore"), translate((0, 4.6, -6.4)))
    return m


MODELS = [
    ("occ_antler_l.pie", lambda: antler(-1), "an antler, the left (on the body's top)"),
    ("occ_antler_r.pie", lambda: antler(1), "an antler, the right"),
    ("occ_nose.pie", nose, "a red nose (on the body's front)"),
    ("occ_gift.pie", gift, "a gift box with a bow (the Repair Bay's patient)"),
    ("occ_duck.pie", duck, "a rubber duck (a body: connector 0 on its head)"),
    ("occ_pumpkin.pie", pumpkin, "a jack-o'-lantern (its face glows)"),
    ("occ_lantern.pie", lantern, "a paper lantern (glows)"),
    ("occ_heart.pie", heart, "a heart"),
    ("occ_egg1.pie", lambda: egg(0), "a painted egg"),
    ("occ_egg2.pie", lambda: egg(1), "a painted egg"),
    ("occ_egg3.pie", lambda: egg(2), "a painted egg"),
    ("occ_rabbit.pie", rabbit, "a rabbit, sitting"),
    ("occ_diya.pie", diya, "an oil lamp (its flame glows)"),
]


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", default=os.path.normpath(os.path.join(here, "..", "..", "data", "base")))
    args = parser.parse_args()
    models = os.path.join(args.out, "menuscene", "models")
    texpages = os.path.join(args.out, "texpages")
    os.makedirs(models, exist_ok=True)
    os.makedirs(texpages, exist_ok=True)
    make_page(os.path.join(texpages, PAGE_NAME))
    for name, build, comment in MODELS:
        build().write(os.path.join(models, name), comment)


if __name__ == "__main__":
    main()
