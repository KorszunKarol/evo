"""Bake the cumulus kit: puffy cloud meshes for the sea of cloud under the island.

    ~/.local/bin/blender4 -b --factory-startup --python tools/look/blender/cumulus_kit.py -- OUT.glb

Deterministic (fixed seed, mathutils noise only). AMBIENT scenery: the simulation
has no clouds, nothing stands on them and they never shade the terrain.

Each variant is a unit-wide cumulus (x extent ~1, base at z = 0, z up), built the
way the cloud is: a flat-based mass budding billows, which bud smaller billows,
upward-biased (cauliflower). The union is voxel-remeshed, lightly displaced and
decimated. Shading data for look_cumulus.gdshader:

- Normals are transferred from a heavily smoothed copy, so each head shades as
  one big soft form (painted clouds), while the silhouette keeps every billow.
- Vertex colour R = ambient occlusion, G = height (0 base .. 1 top),
  B = per-billow tone (which billow the vertex belongs to), A = 1.
"""
from __future__ import annotations

import math
import random
import sys

import bmesh
import bpy
from mathutils import Vector, noise
from mathutils.kdtree import KDTree

SEED = 20261107
VARIANTS = 6
VOXEL = 0.0085
TARGET_TRIS = 9000


def smoothstep(a: float, b: float, x: float) -> float:
    t = min(max((x - a) / (b - a), 0.0), 1.0)
    return t * t * (3.0 - 2.0 * t)


def billows(rng: random.Random, variant: int) -> list[tuple[Vector, float]]:
    """Sphere list (centre, radius) for one cumulus."""
    out: list[tuple[Vector, float]] = []
    # Footprint: 2-4 towers along x, the middle one tallest, on a shared flat mass.
    towers = 2 + variant % 3
    span = 0.5
    for t in range(towers):
        x = -span * 0.5 + span * (t + 0.5) / towers + rng.uniform(-0.06, 0.06)
        y = rng.uniform(-0.08, 0.08)
        mid = 1.0 - abs((t + 0.5) / towers - 0.5) * 1.4
        r = rng.uniform(0.17, 0.23) * (0.75 + 0.35 * mid)
        out.append((Vector((x, y, r * 0.55)), r))
    # Base mass: flattened row so the bottom reads as one shelf.
    for i in range(7):
        x = rng.uniform(-0.42, 0.42)
        y = rng.uniform(-0.16, 0.16)
        r = rng.uniform(0.09, 0.14)
        out.append((Vector((x, y, r * 0.35)), r))
    # Budding: each generation sprouts smaller billows on the upper surface.
    frontier = list(out[:towers])
    for gen in range(3):
        nxt = []
        for c, r in frontier:
            for _ in range(rng.randint(3, 5) if gen < 2 else rng.randint(2, 4)):
                az = rng.uniform(0, math.tau)
                # Upward bias: buds sit on the top and shoulders, not underneath.
                el = rng.uniform(0.15, 1.35)
                d = Vector((math.cos(az) * math.cos(el), math.sin(az) * math.cos(el) * 0.7, math.sin(el)))
                rr = r * rng.uniform(0.42, 0.62)
                cc = c + d * (r * 0.92)
                if cc.z - rr < 0.0:
                    continue
                out.append((cc, rr))
                nxt.append((cc, rr))
        frontier = nxt
    return out


def build(variant: int) -> bpy.types.Object:
    rng = random.Random(SEED + 7919 * variant)
    spheres = billows(rng, variant)
    bm = bmesh.new()
    for c, r in spheres:
        verts = bmesh.ops.create_icosphere(bm, subdivisions=3, radius=r)["verts"]
        for v in verts:
            v.co += c
    mesh = bpy.data.meshes.new(f"Cumulus{variant}")
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(f"Cumulus{variant}", mesh)
    bpy.context.collection.objects.link(obj)
    remesh(obj, VOXEL)
    displace(obj, variant)
    flatten_base(obj)
    smooth(obj, 2)
    decimate(obj)
    for poly in obj.data.polygons:
        poly.use_smooth = True
    soft_normals(obj)
    bake_colors(obj, spheres)
    return obj


def apply_modifier(obj: bpy.types.Object, mod: bpy.types.Modifier) -> None:
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.modifier_apply(modifier=mod.name)


def remesh(obj: bpy.types.Object, size: float) -> None:
    mod = obj.modifiers.new("remesh", "REMESH")
    mod.mode = "VOXEL"
    mod.voxel_size = size
    apply_modifier(obj, mod)


def displace(obj: bpy.types.Object, variant: int) -> None:
    """Small lumpy breakup so billows are not perfect spheres."""
    noise.seed_set(SEED + variant)
    for v in obj.data.vertices:
        q = v.co * 9.0
        bump = noise.fractal(q, 0.6, 2.0, 3) * 0.012
        v.co = v.co + v.normal * bump


def flatten_base(obj: bpy.types.Object) -> None:
    """Cumulus have flat bases: squash everything below a small height to a shelf."""
    for v in obj.data.vertices:
        if v.co.z < 0.02:
            v.co.z = 0.02 * smoothstep(-0.2, 0.02, v.co.z)


def smooth(obj: bpy.types.Object, iterations: int) -> None:
    mod = obj.modifiers.new("smooth", "CORRECTIVE_SMOOTH")
    mod.iterations = iterations
    mod.smooth_type = "LENGTH_WEIGHTED"
    mod.use_only_smooth = True
    apply_modifier(obj, mod)


def decimate(obj: bpy.types.Object) -> None:
    obj.data.calc_loop_triangles()
    tris = len(obj.data.loop_triangles)
    if tris <= TARGET_TRIS:
        return
    mod = obj.modifiers.new("decimate", "DECIMATE")
    mod.ratio = TARGET_TRIS / tris
    mod.use_collapse_triangulate = True
    apply_modifier(obj, mod)


def soft_normals(obj: bpy.types.Object) -> None:
    """Transfer normals from a blobby proxy: big soft forms, crisp silhouette."""
    proxy = obj.copy()
    proxy.data = obj.data.copy()
    bpy.context.collection.objects.link(proxy)
    remesh(proxy, 0.03)
    mod = proxy.modifiers.new("blob", "SMOOTH")
    mod.factor = 1.0
    mod.iterations = 40
    apply_modifier(proxy, mod)
    xfer = obj.modifiers.new("soft", "DATA_TRANSFER")
    xfer.object = proxy
    xfer.use_loop_data = True
    xfer.data_types_loops = {"CUSTOM_NORMAL"}
    xfer.loop_mapping = "POLYINTERP_NEAREST"
    xfer.mix_factor = 0.75
    apply_modifier(obj, xfer)
    bpy.data.objects.remove(proxy)


def bake_colors(obj: bpy.types.Object, spheres: list[tuple[Vector, float]]) -> None:
    mesh = obj.data
    attr = mesh.color_attributes.new("Col", "FLOAT_COLOR", "POINT")
    mesh.color_attributes.active_color = attr
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = 32
    scene.render.bake.target = "VERTEX_COLORS"
    mat = bpy.data.materials.new("CumulusBake")
    mat.use_nodes = True
    mesh.materials.append(mat)
    bpy.ops.object.select_all(action="DESELECT")
    bpy.context.view_layer.objects.active = obj
    obj.select_set(True)
    bpy.ops.object.bake(type="AO")
    ao = [attr.data[i].color[0] for i in range(len(mesh.vertices))]
    top = max(v.co.z for v in mesh.vertices)
    # Tone: the billow a vertex belongs to (nearest sphere surface), hashed.
    tree = KDTree(len(spheres))
    for i, (c, _) in enumerate(spheres):
        tree.insert(c, i)
    tree.balance()
    tones = [random.Random(SEED * 31 + i).random() for i in range(len(spheres))]
    for i, v in enumerate(mesh.vertices):
        best = min(tree.find_n(v.co, 6), key=lambda hit: abs(hit[2] - spheres[hit[1]][1]))
        attr.data[i].color = (ao[i], v.co.z / top, tones[best[1]], 1.0)
    mesh.materials.clear()


def main() -> int:
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    out = argv[0] if argv else "cumulus_kit.glb"
    bpy.ops.wm.read_factory_settings(use_empty=True)
    objs = []
    for variant in range(VARIANTS):
        obj = build(variant)
        obj.location.x = variant * 1.5
        objs.append(obj)
        obj.data.calc_loop_triangles()
        print(f"[CUMULUS] variant {variant} verts={len(obj.data.vertices)} tris={len(obj.data.loop_triangles)}")
    bpy.ops.object.select_all(action="DESELECT")
    for obj in objs:
        obj.select_set(True)
    kwargs = dict(filepath=out, export_format="GLB", use_selection=True, export_materials="NONE",
                  export_normals=True, export_texcoords=False, export_apply=True)
    bpy.ops.export_scene.gltf(export_vertex_color="ACTIVE", **kwargs)
    print(f"[CUMULUS] wrote {out}")
    return 0


if __name__ == "__main__":
    main()
