"""Creature rest geometry A/B. Run with python3 and NumPy, optionally pass a retained SQLite path."""

import sqlite3
import sys
from collections import OrderedDict
from dataclasses import dataclass
from functools import lru_cache
from pathlib import Path
from time import perf_counter_ns

import numpy as np


@dataclass
class Sweep:
    name: str
    rings: np.ndarray  # increasing axial metre, transverse centre (2), elliptical radii (2)
    sides: int
    bones: tuple = (0, 0)
    knee: float = 0

    def world(self, local):
        if self.name == "leg":
            return local[:, [1, 0, 2]] * [-1, 1, 1]
        return local


def fixture(count, flags, neck=0.14, tail=0.22, armour=0.5):
    row = np.zeros(80, dtype=np.float32)
    row[33:40] = count, sum(flags), 0, neck, tail, armour, 0.6
    segments = row[40:].reshape(8, 5)
    for i in range(count):
        segments[i] = (
            0.18 + 0.03 * (i % 3),
            0.21 + 0.02 * (i % 2),
            0.34 + 0.02 * (i % 3),
            0.042,
            flags[i],
        )
    legs = segments[segments[:, 4] == 1]
    row[35] = 0.9 * legs[:, 2].mean() if len(legs) else 0
    return row


def anatomy(row):
    count = int(row[33])
    seg = row[40 : 40 + 5 * count].reshape(-1, 5)
    hip, neck, tail, armour, mouth = map(float, row[35:40])
    trunk = sum(seg[:, 0])
    front = (trunk + 0.6 * tail - 0.7 * neck - 0.7 * seg[0, 1]) / 2
    ends = front - np.cumsum(seg[:, 0], dtype=float)
    mid = ends + seg[:, 0] / 2
    cy = hip + max(seg[:, 1]) / 2
    parts = []

    def add(name, rings, sides, bones=(0, 0), knee=0):
        parts.append(Sweep(name, np.array(rings, dtype=float), sides, bones, knee))

    rear = front - trunk
    rings = [(rear, cy, 0, 0.30 * seg[-1, 1], 0.30 * seg[-1, 1])]
    for x, (_, girth, *_) in zip(mid[::-1], seg[::-1]):
        rings.append((x, cy, 0, girth / 2, girth / 2))
    rings.append((front, cy, 0, 0.32 * seg[0, 1], 0.32 * seg[0, 1]))
    add("trunk", rings, 16)
    r = 0.35 * seg[0, 1]
    face = front + 0.7 * neck
    hy = cy + 0.6 * neck
    if neck:
        add(
            "neck",
            [(front - r / 4, cy, 0, 0.8 * r, 0.8 * r), (face + r / 4, hy, 0, 0.7 * r, 0.7 * r)],
            12,
            (1, 1),
        )
    if tail:
        add(
            "tail",
            [
                (rear - 0.6 * tail, cy - 0.20 * min(tail, cy), 0, 0.012 * r, 0.012 * r),
                (rear - 0.3 * tail, cy, 0, 0.18 * r, 0.17 * r),
                (rear + 0.06 * seg[-1, 0], cy, 0, 0.28 * seg[-1, 1], 0.25 * seg[-1, 1]),
            ],
            12,
            (2, 2),
        )
    add(
        "head",
        [
            (face - 0.08 * r, hy, 0, 0.31 * r, 0.5 * r),
            (face + 0.62 * r, hy, 0, 0.85 * r, r),
            (face + 1.15 * r, hy + 0.12 * r, 0, 0.57 * r, 0.83 * r),
            (face + 2 * r, hy + 0.18 * r, 0, 0.16 * r, (0.28 + 0.3 * mouth) * r),
        ],
        16,
        (1, 1),
    )
    add(
        "jaw",
        [
            (face + 0.63 * r, hy - 0.42 * r, 0, 0.32 * r, 0.78 * r),
            (face + 1.55 * r, hy - 0.37 * r, 0, 0.15 * r, (0.34 + 0.30 * mouth) * r),
            (face + 1.96 * r, hy - 0.32 * r, 0, 0.10 * r, 0.38 * r),
        ],
        12,
        (1, 1),
    )
    for sign in (-1, 1):
        ex, ey, ez, er = face + 0.85 * r, hy + 0.30 * r, sign * 0.85 * r, 0.20 * r
        add(
            "eye",
            [
                (ex + u * er, ey, ez, v * er, v * er)
                for u, v in [(-0.98, 0.2), (-0.70, 0.714), (0, 1), (0.70, 0.714), (0.98, 0.2)]
            ],
            12,
            (1, 1),
        )
    leg = 0
    for x, (length, girth, reach, thickness, legs) in zip(mid, seg):
        if armour or row[24] > 0:
            add(
                "plate",
                [
                    (x + u * length, cy + v * girth, 0, h * girth, w * girth)
                    for u, v, h, w in [
                        (-0.46, 0.36, 0.06, 0.22),
                        (-0.1, 0.42, 0.08 + 0.04 * armour, 0.32),
                        (0.43, 0.38, 0.05, 0.26),
                    ]
                ],
                8,
            )
        if not legs:
            continue
        radius = thickness / 2
        root_y = hip
        drop = min(root_y, 0.9 * reach)
        knee_y = root_y - 0.5 * drop
        for sign in (-1, 1):
            z = sign * 0.29 * girth
            splay = (0.1 if row[34] == 1 else 0.3) * reach
            foot_z = z + sign * splay
            bend = 0.5 * np.sqrt(max(0, reach**2 - drop**2 - splay**2))
            rings = [
                (root_y - drop, -x, foot_z, radius * 0.95, radius * 0.68),
                (root_y - drop + 0.10 * drop, -x, foot_z, radius * 0.62, radius * 0.60),
                (knee_y, -x - bend, (foot_z + z) / 2, radius * 0.70, radius * 0.73),
                (root_y - 0.19 * drop, -x - 0.4 * bend, 0.8 * z + 0.2 * foot_z, radius, radius),
                (cy - 0.24 * girth, -x, z, radius, radius),
            ]
            add("leg", rings, 10, (3 + 2 * leg, 4 + 2 * leg), knee_y)
            leg += 1
    return parts


@lru_cache(None)
def topology(n, sides):
    theta = np.arange(sides) * 2 * np.pi / sides
    circle = np.column_stack((np.cos(theta), np.sin(theta)))
    ring = np.arange(sides)
    neighbor = np.roll(ring, -1)
    a = (np.arange(n - 1)[:, None] * sides + ring).ravel()
    b = (np.arange(n - 1)[:, None] * sides + neighbor).ravel()
    triangles = np.vstack(
        (
            np.column_stack((a, b, a + sides)),
            np.column_stack((b, b + sides, a + sides)),
            np.column_stack((ring, np.full(sides, n * sides), neighbor)),
            np.column_stack(
                (ring + (n - 1) * sides, neighbor + (n - 1) * sides, np.full(sides, n * sides + 1))
            ),
        )
    )
    return circle, triangles


def rings_mesh(p):
    r = p.rings
    circle, faces = topology(len(r), p.sides)
    xyz = np.empty((len(r), p.sides, 3))
    xyz[:, :, 0] = r[:, :1]
    xyz[:, :, 1:] = r[:, None, 1:3] + r[:, None, 3:] * circle
    return np.vstack((xyz.reshape(-1, 3), r[[0, -1], :3])), faces


def contour_mesh(p, pitch_scale):
    """Surface nets on a feature-local brick. Refine small radii down to 2 mm pitch."""
    r = p.rings
    h = pitch_scale * min(0.010, max(0.002, np.max(r[:, 3:]) / 5))
    lo = np.r_[r[0, 0], (r[:, 1:3] - r[:, 3:]).min(axis=0)]
    hi = np.r_[r[-1, 0], (r[:, 1:3] + r[:, 3:]).max(axis=0)]
    origin = lo - 1.31 * h
    x, y, z = [o + np.arange(int(np.ceil((end - o) / h)) + 3) * h for o, end in zip(origin, hi)]
    cy, cz, ry, rz = [np.interp(x, r[:, 0], r[:, i])[:, None, None] for i in range(1, 5)]
    radial = (np.sqrt(((y[None, :, None] - cy) / ry) ** 2 + ((z - cz) / rz) ** 2) - 1) * np.minimum(
        ry, rz
    )
    field = np.maximum(radial, np.maximum(r[0, 0] - x, x - r[-1, 0])[:, None, None])
    inside = field < 0
    shape = tuple(s - 1 for s in field.shape)
    total = np.zeros((*shape, 3))
    degree = np.zeros(shape, dtype=np.int8)
    faces = []
    for axis in range(3):
        # (u,v,axis) is a right-handed permutation.
        u, v = (axis + 1) % 3, (axis + 2) % 3
        d = np.eye(3, dtype=int)
        start, end = [slice(None)] * 3, [slice(None)] * 3
        start[axis], end[axis] = slice(None, -1), slice(1, None)
        low, high = field[tuple(start)], field[tuple(end)]
        edge = np.column_stack(np.where(inside[tuple(start)] != inside[tuple(end)]))
        at = tuple(edge.T)
        t = low[at] / (low[at] - high[at])
        points = edge + t[:, None] * d[axis]
        quad = []
        for offset in [0 * d[u], d[u], d[u] + d[v], d[v]]:
            cells = edge - offset
            addr = tuple(cells.T)
            total[addr] += points
            degree[addr] += 1
            quad.append(np.ravel_multi_index(addr, shape))
        quads = np.array(quad).T
        reverse = low[at] > 0
        quads[reverse] = quads[reverse, ::-1]
        faces.extend([quads[:, [0, 1, 2]], quads[:, [0, 2, 3]]])
    active = degree > 0
    ids = np.cumsum(active.ravel()) - 1
    return origin + h * total[active] / degree[active, None], ids[np.vstack(faces)]


def build(row, pitch_scale=0):
    vertices, indices, spans = [], [], []
    offset = 0
    for part in anatomy(row):
        local, tri = contour_mesh(part, pitch_scale) if pitch_scale else rings_mesh(part)
        r = part.rings
        xyz = part.world(local)
        face = np.cross(xyz[tri[:, 1]] - xyz[tri[:, 0]], xyz[tri[:, 2]] - xyz[tri[:, 0]])
        normals = np.zeros_like(xyz)
        for j in range(3):
            for k in range(3):
                normals[:, k] += np.bincount(tri[:, j], face[:, k], minlength=len(xyz))
        normals /= np.linalg.norm(normals, axis=1)[:, None]
        axis = local[:, 0]
        centers = np.column_stack((axis, *(np.interp(axis, r[:, 0], r[:, i]) for i in (1, 2))))
        packed = np.zeros((len(xyz), 12), dtype=np.float32)
        packed[:, :3], packed[:, 3:6], packed[:, 6:9] = xyz, normals, part.world(centers)
        attr = packed.view(np.uint8)[:, 36:40]
        attr[:, :2] = part.bones
        attr[:, 2] = (
            255
            if part.name != "leg"
            else np.around(255 * np.clip(0.5 + (axis - part.knee) / (2 * r[2, 3]), 0, 1))
        )
        attr[:, 3] = ("trunk", "neck", "tail", "head", "jaw", "eye", "plate", "leg").index(part.name)
        packed[:, 10:] = r[:, 3:].max(), 1.0  # reference radius, cavity visibility
        vertices.append(packed)
        indices.append((tri[:, ::-1] + offset).astype(np.int32))  # Godot clockwise
        spans.append((part, slice(offset, offset + len(xyz)), tri))
        offset += len(xyz)
    return np.vstack(vertices), np.vstack(indices), spans


def section(vertices, tri, x, z):
    """World Y intersections of the triangle soup on a vertical sight line."""
    points = vertices[tri, :3]
    a, e, f = points[:, 0], points[:, 1] - points[:, 0], points[:, 2] - points[:, 0]
    dx, dz = x - a[:, 0], z - a[:, 2]
    det = e[:, 0] * f[:, 2] - f[:, 0] * e[:, 2]
    with np.errstate(divide="ignore", invalid="ignore"):
        u, v = (dx * f[:, 2] - dz * f[:, 0]) / det, (dz * e[:, 0] - dx * e[:, 2]) / det
        keep = (u >= 0) & (v >= 0) & (u + v <= 1)
    return a[keep, 1] + u[keep] * e[keep, 1] + v[keep] * f[keep, 1]


def inspect(mesh, analytical):
    vertices, triangles, spans = mesh
    assert np.isfinite(vertices).all() and triangles.min() == 0 and triangles.max() == len(vertices) - 1
    nonmanifold = 0
    knee_motion = []
    for part, span, tri in spans:
        xyz = vertices[span, :3]
        face = np.cross(xyz[tri[:, 1]] - xyz[tri[:, 0]], xyz[tri[:, 2]] - xyz[tri[:, 0]])
        assert np.all(np.linalg.norm(face, axis=1) > 0)
        assert np.einsum("ij,ij->", xyz[tri[:, 0]], face) > 0
        edges = np.sort(np.vstack([tri[:, [0, 1]], tri[:, [1, 2]], tri[:, [2, 0]]]), axis=1)
        counts = np.unique(edges, axis=0, return_counts=True)[1]
        assert np.all(counts >= 2)
        nonmanifold += np.count_nonzero(counts != 2)
        if part.name == "jaw":
            x = part.rings[-2, 0] + 0.58 * (part.rings[-1, 0] - part.rings[-2, 0])
            jaw = section(vertices[span], tri, x, 0.00011)
        if part.name == "head":
            head, head_tri = vertices[span], tri
        if part.name == "leg":
            weights = vertices[span].view(np.uint8)[:, 38] / 255.0
            assert weights.min() == 0 and weights.max() == 1
            # Isolate a 30-degree knee flexion with the hip fixed.
            knee = part.world(part.rings[[2], :3])[0]
            c, s = np.cos(np.pi / 6), np.sin(np.pi / 6)
            rotation = np.array([[c, -s, 0], [s, c, 0], [0, 0, 1]])
            posed = xyz + (1 - weights[:, None]) * ((xyz - knee) @ rotation.T - (xyz - knee))
            assert np.allclose(posed[weights == 1], xyz[weights == 1])
            shin = weights == 0
            assert np.allclose(
                np.linalg.norm(posed[shin] - knee, axis=1), np.linalg.norm(xyz[shin] - knee, axis=1)
            )
            knee_motion.append(np.linalg.norm(posed - xyz, axis=1).max())
    if analytical:
        assert nonmanifold == 0
    gap = 1000 * (section(head, head_tri, x, 0.00011).min() - jaw.max())
    return gap, nonmanifold, 1000 * max(knee_motion, default=0)


def lru(trace, capacity):
    cache = OrderedDict()
    hits = 0
    for key in trace:
        if key in cache:
            hits += 1
            cache.move_to_end(key)
        else:
            cache[key] = None
            if len(cache) > capacity:
                cache.popitem(last=False)
    return hits, len(trace)


def verify_contract():
    # Two records catch a stride error; IDs exceeding binary32 and binary64 precision.
    rows = np.stack([fixture(1, [0], 0, 0, 0), fixture(8, [1] * 8)])
    rows[:, :33] = np.arange(66, dtype=np.float32).reshape(2, 33)
    raw = rows.tobytes()
    ids = np.array([2**24 + 1, 2**63 + 1], dtype=np.uint64).view(np.int64)
    assert list(ids.view(np.uint64)) == [2**24 + 1, 2**63 + 1]
    for i, n in enumerate((1, 8)):
        row = np.frombuffer(raw, dtype=np.float32, count=80, offset=i * 320)
        assert np.array_equal(row[:33], rows[i, :33])
        assert row[33] == n and row[34] == row[44:80:5].sum()
        assert np.all(row[40 + 5 * n :] == 0)
    # Check the shader's float32 inversion against the CPU's two stripe endpoints and mean.
    p, g, a = np.random.default_rng(73).random((3, 1024))
    mean = (0.12 + 0.64 * p).astype(np.float32)
    decoded = (mean - 0.12) / 0.64
    green = (0.10 + 0.68 * g).astype(np.float32)
    errors = []
    for stripe in (-1, 0, 1):
        r = p + stripe * a * np.minimum(p, 1 - p)
        gpu = decoded + stripe * a.astype(np.float32) * np.minimum(decoded, 1 - decoded)
        errors.extend(
            (
                abs(0.12 + 0.64 * gpu - (0.12 + 0.64 * r)).max(),
                abs(0.12 + 0.64 * (1 - gpu) - (0.12 + 0.64 * (1 - r))).max(),
                abs(green - (0.10 + 0.68 * g)).max(),
            )
        )
    assert max(errors) < 3e-7
    print(f"ABI {len(raw)} bytes / 2 rows; optical max channel error {max(errors):.2g}")


def legacy_gap(row):
    parts = {part.name: part.rings for part in anatomy(row)}
    jaw, head = parts["jaw"], parts["head"]
    x = jaw[-2, 0] + 0.58 * (jaw[-1, 0] - jaw[-2, 0])
    j, h = [[np.interp(x, r[:, 0], r[:, i]) for i in range(1, 5)] for r in (jaw, head)]
    y = np.linspace(j[0] + j[2], h[0] - h[2], 1025)
    d1, d2 = y - j[0] - j[2], h[0] - y - h[2]
    k = 0.04
    field = np.minimum(d1, d2) - np.maximum(k - np.abs(d1 - d2), 0) ** 2 / (4 * k)
    print(
        f"analytic gap {(y[-1] - y[0]) * 1000:.3f} mm; smooth-min k=40 mm "
        f"maximum field in gap {1000 * field.max():.3f} mm"
    )
    assert y[-1] > y[0] and field.max() < 0


def main():
    verify_contract()
    ref = fixture(3, [1, 0, 1])
    legacy_gap(ref)
    payloads = []
    for name, row in [
        ("minimum", fixture(1, [0], 0, 0, 0)),
        ("reference", ref),
        ("maximum", fixture(8, [1] * 8)),
    ]:
        for method, pitch_scale in (
            [("rings", 0), ("brick", 1), ("coarse", 6)] if name == "reference" else [("rings", 0)]
        ):
            times = []
            for i in range(8 if method == "rings" else 4):
                variant = row.copy()
                variant[39] += 0.002 * i
                t = perf_counter_ns()
                mesh = build(variant, pitch_scale)
                times.append((perf_counter_ns() - t) / 1000)
            mesh = build(row, pitch_scale)
            if method == "coarse":
                v, f, spans = mesh
                missing = [part.name for part, span, _ in spans if span.start == span.stop]
                assert missing == ["jaw", "plate"]
                print(
                    f"{name} coarse V={len(v)} T={len(f)} bytes={v.nbytes + f.nbytes} "
                    f"median_us={np.median(times[1:]):.0f} missing={missing}"
                )
                continue
            gap, edges, flex = inspect(mesh, method == "rings")
            assert gap > 0
            v, f, _ = mesh
            if method == "rings":
                n, pairs = map(int, row[33:35])
                neck, tail = (int(value > 0) for value in row[36:38])
                plates = n if row[38] or row[24] > 0 else 0
                assert len(v) == 262 + 16 * n + 26 * neck + 38 * tail + 26 * plates + 104 * pairs
                assert len(f) == 504 + 32 * n + 48 * neck + 72 * tail + 48 * plates + 200 * pairs
                assert abs(v[:, 1].min()) < 1e-6
            payloads.append(v.nbytes + f.nbytes)
            print(
                f"{name:9} {method:5} V={len(v)} T={len(f)} bytes={v.nbytes + f.nbytes} "
                f"median_us={np.median(times[1:]):.0f} jaw_gap_mm={gap:.3f} nonmanifold_edges={edges} flex_mm={flex:.2f}"
            )
    print("LRU population species genomes capacity hits requests")
    for population, species in [(60, 20), (500, 50)]:
        for genomes in (species, population):
            trace = [i % genomes for _ in range(100) for i in range(population)]
            for cap in (64, 512):
                print("LRU", population, species, genomes, cap, *lru(trace, cap))
    print("resident_genomes / mesh bytes: min rings, reference rings, reference bricks, max rings")
    for residents in (20, 50, 60, 500):
        print("mesh_payload_bytes", residents, *(b * residents for b in payloads))
    if len(sys.argv) > 1:
        with sqlite3.connect(
            Path(sys.argv[1]).resolve().as_uri() + "?mode=ro&immutable=1", uri=True
        ) as db:
            trace = [
                r[0]
                for r in db.execute(
                    "SELECT genome_id FROM entity_snapshots "
                    "WHERE kind='creature' AND alive=1 AND reason='periodic' ORDER BY tick,entity_id"
                )
            ]
        for cap in (64, 512):
            print("retained", len(set(trace)), cap, *lru(trace, cap))


if __name__ == "__main__":
    main()
