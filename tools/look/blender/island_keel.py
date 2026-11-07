"""Bake the floating island's rock keel: the mass hanging under the soil cut.

    ~/.local/bin/blender4 -b --factory-startup --python tools/look/blender/island_keel.py -- OUT.glb

Deterministic (fixed seed; Blender procedural textures and mathutils noise only).
Built for a unit footprint: the top rim covers the square [0,1] x [0,1] at
height 0 (Godot Y up) with a slight overhanging lip, so WorldRenderer can scale
it to any island span and seat it under the vertical soil cut faces it builds
from the live terrain. Everything here is AMBIENT geology: not simulated, nothing
stands on it.

Method (sculpt-like, not a loft): block the mass out as a union of rock bodies
(a shoulder slab and hanging lobes), voxel-remesh into one watertight surface,
carve it with crag/strata displacement, decimate, then bake vertex colours:
R = ambient occlusion, G = convexity (0.5 flat, >0.5 ridges, <0.5 crevices),
B = up-facing ledge mask.
"""
from __future__ import annotations

import math
import sys

import bmesh
import bpy
from mathutils import Vector, noise

SEED = 20261106
VOXEL = 0.0065        # remesh resolution, in island spans
TARGET_TRIS = 36000
LIP = 1.025           # rim overhang so the soil cut seam hides under rock
STRATA_BANDS = 11.0   # ledges per unit depth near the top

# Rock bodies: (centre x, y, z, radii x, y, z). The shoulder holds the square
# rim; lobes sag to different depths so the underside reads as rock, not a cone.
BODIES = [
    (0.50, 0.50, -0.07, 0.50, 0.50, 0.10),
    (0.50, 0.52, -0.20, 0.40, 0.38, 0.18),
    (0.36, 0.40, -0.34, 0.20, 0.19, 0.20),
    (0.62, 0.40, -0.38, 0.17, 0.16, 0.24),
    (0.48, 0.64, -0.31, 0.21, 0.17, 0.16),
    (0.52, 0.48, -0.52, 0.11, 0.10, 0.19),
    (0.69, 0.64, -0.25, 0.13, 0.12, 0.13),
    (0.27, 0.62, -0.22, 0.12, 0.13, 0.12),
    (0.56, 0.43, -0.68, 0.045, 0.045, 0.09),
]


def smoothstep(a: float, b: float, x: float) -> float:
    t = min(max((x - a) / (b - a), 0.0), 1.0)
    return t * t * (3.0 - 2.0 * t)


def block_out() -> bpy.types.Object:
    """Union of a square shoulder slab and ellipsoid lobes, as one mesh."""
    bm = bmesh.new()
    slab = bmesh.ops.create_cube(bm, size=1.0)["verts"]
    for v in slab:
        v.co = Vector((0.5 + v.co.x * LIP, 0.5 + v.co.y * LIP, -0.05 + v.co.z * 0.14))
    for cx, cy, cz, rx, ry, rz in BODIES:
        verts = bmesh.ops.create_uvsphere(bm, u_segments=48, v_segments=24, radius=1.0)["verts"]
        for v in verts:
            v.co = Vector((cx + v.co.x * rx, cy + v.co.y * ry, cz + v.co.z * rz))
    mesh = bpy.data.meshes.new("IslandKeel")
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new("IslandKeel", mesh)
    bpy.context.collection.objects.link(obj)
    return obj


def apply_modifier(obj: bpy.types.Object, mod: bpy.types.Modifier) -> None:
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.modifier_apply(modifier=mod.name)


def remesh(obj: bpy.types.Object, size: float) -> None:
    mod = obj.modifiers.new("remesh", "REMESH")
    mod.mode = "VOXEL"
    mod.voxel_size = size
    apply_modifier(obj, mod)


def carve(obj: bpy.types.Object) -> None:
    """Crag, gullies and strata, displaced along normals and fading to zero at the rim."""
    noise.seed_set(SEED)
    mesh = obj.data
    mesh.calc_loop_triangles()
    for v in mesh.vertices:
        p = v.co
        depth = max(0.0, -p.z)
        # Keep the top 2 % of depth untouched so the rim stays a clean square.
        w = smoothstep(0.012, 0.06, depth)
        n = v.normal
        q = Vector((p.x * 3.0, p.y * 3.0, p.z * 2.2))
        # Big planar facets (Voronoi cells) read as painted rock; small ones as sponge.
        crag = noise.voronoi(q * 0.85, distance_metric="DISTANCE", exponent=2.5)[0][0]
        facets = 0.06 * (crag - 0.35)
        gully = -0.035 * smoothstep(0.55, 0.85, 1.0 - abs(noise.noise(Vector((q.x * 2.4, q.y * 2.4, q.z * 0.25)))))
        band = depth * STRATA_BANDS + 0.6 * noise.noise(Vector((p.x * 4.0, p.y * 4.0, 3.1)))
        ledge = 0.018 * (1.0 - (band - math.floor(band))) ** 4 * (1.0 - smoothstep(0.3, 0.6, depth))
        rough = 0.004 * noise.fractal(q * 6.0, 0.5, 2.1, 3)
        offset = (facets + gully + rough) * w
        # Ledges push horizontally so they make shelves, not bumps.
        horizontal = Vector((n.x, n.y, 0.0))
        if horizontal.length > 1e-4:
            horizontal.normalize()
        v.co = p + n * offset + horizontal * ledge * w


def clip_top(obj: bpy.types.Object) -> None:
    """Remove everything above the rim plane and outside the lipped footprint."""
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    half = 0.5 * LIP
    planes = [((0, 0, 0), (0, 0, 1)), ((0.5 + half, 0, 0), (1, 0, 0)), ((0.5 - half, 0, 0), (-1, 0, 0)),
              ((0, 0.5 + half, 0), (0, 1, 0)), ((0, 0.5 - half, 0), (0, -1, 0))]
    for co, no in planes:
        geom = bm.verts[:] + bm.edges[:] + bm.faces[:]
        bmesh.ops.bisect_plane(bm, geom=geom, plane_co=co, plane_no=no, clear_outer=True)
    bm.to_mesh(obj.data)
    bm.free()


def smooth(obj: bpy.types.Object, iterations: int) -> None:
    """Relax voxel stair-steps while keeping the carved facets."""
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


def bake_vertex_colors(obj: bpy.types.Object) -> None:
    mesh = obj.data
    attr = mesh.color_attributes.new("Col", "FLOAT_COLOR", "POINT")
    mesh.color_attributes.active_color = attr
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = 64
    scene.render.bake.target = "VERTEX_COLORS"
    mat = bpy.data.materials.new("KeelBake")
    mat.use_nodes = True
    mesh.materials.append(mat)
    # Bake AO with a temporary lid so the rim is occluded as if the island sat on it.
    lid_mesh = bpy.data.meshes.new("lid")
    bm = bmesh.new()
    bmesh.ops.create_grid(bm, x_segments=1, y_segments=1, size=0.6)
    for v in bm.verts:
        v.co = Vector((0.5 + v.co.x * 2.0, 0.5 + v.co.y * 2.0, 0.002))
    bm.to_mesh(lid_mesh)
    bm.free()
    lid = bpy.data.objects.new("lid", lid_mesh)
    bpy.context.collection.objects.link(lid)
    bpy.ops.object.select_all(action="DESELECT")
    bpy.context.view_layer.objects.active = obj
    obj.select_set(True)
    bpy.ops.object.bake(type="AO")
    bpy.data.objects.remove(lid)
    ao = [attr.data[i].color[0] for i in range(len(mesh.vertices))]
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bm.verts.ensure_lookup_table()
    convex = []
    for v in bm.verts:
        if not v.link_edges:
            convex.append(0.5)
            continue
        acc = sum(((e.other_vert(v).co - v.co).normalized().dot(v.normal) for e in v.link_edges), 0.0)
        convex.append(min(max(0.5 - 1.6 * acc / len(v.link_edges), 0.0), 1.0))
    bm.free()
    for i, v in enumerate(mesh.vertices):
        attr.data[i].color = (ao[i], convex[i], smoothstep(0.55, 0.9, v.normal.z), 1.0)


def to_godot_axes(obj: bpy.types.Object) -> None:
    # Authored in Godot-style coordinates (x, y footprint, z up); the glTF
    # exporter maps Blender (x, y, z) to Godot (x, z, -y), so flip y here.
    # The mirror inverts the winding; the sculpt's slab/remesh output arrives
    # inward-facing, so the two cancel and no flip_normals() is needed
    # (verified in Godot: with the flip the keel rendered inside out).
    for v in obj.data.vertices:
        v.co.y = -v.co.y
    obj.data.update()


def main() -> int:
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    out = argv[0] if argv else "island_keel.glb"
    bpy.ops.wm.read_factory_settings(use_empty=True)
    obj = block_out()
    remesh(obj, VOXEL * 2.0)
    carve(obj)
    remesh(obj, VOXEL)
    smooth(obj, 6)
    clip_top(obj)
    decimate(obj)
    for poly in obj.data.polygons:
        poly.use_smooth = True
    bake_vertex_colors(obj)
    to_godot_axes(obj)
    obj.data.materials.clear()
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    kwargs = dict(filepath=out, export_format="GLB", use_selection=True, export_materials="NONE",
                  export_normals=True, export_texcoords=False, export_apply=True)
    try:
        bpy.ops.export_scene.gltf(export_vertex_color="ACTIVE", **kwargs)
    except TypeError:
        bpy.ops.export_scene.gltf(export_colors=True, **kwargs)
    print(f"[KEEL] wrote {out} verts={len(obj.data.vertices)} faces={len(obj.data.polygons)}")
    return 0


if __name__ == "__main__":
    main()
