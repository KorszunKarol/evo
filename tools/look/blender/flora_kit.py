"""Bake the Painted World plant kit: low-poly meshes for the textures from flora_textures.py.

    ~/.local/bin/blender4 -b --factory-startup --python tools/look/blender/flora_kit.py -- SRC_DIR OUT_DIR

Deterministic (fixed seed). One .glb per kit plant with its painted texture
embedded; PlantRenderer normalises each to a unit box and the sim scales it.
Budgets come from the live per-species cost (art_bible.md): the photo scans were
1.3k-14k triangles with heavy alpha overdraw; these are 20-400 triangles.

Shading: crowns carry custom normals pointing away from the crown centre and
fronds/blades lean their normals up, so look_light's LOOK_FOLIAGE ramp shades
each plant as one soft painted mass instead of card-by-card.
"""
from __future__ import annotations

import math
import random
import sys
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix, Vector

SEED = 20261107


def material(name: str, image_path: Path) -> bpy.types.Material:
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    nodes = mat.node_tree.nodes
    bsdf = nodes["Principled BSDF"]
    tex = nodes.new("ShaderNodeTexImage")
    tex.image = bpy.data.images.load(str(image_path))
    mat.node_tree.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    mat.node_tree.links.new(tex.outputs["Alpha"], bsdf.inputs["Alpha"])
    bsdf.inputs["Roughness"].default_value = 0.85
    return mat


class Builder:
    """Accumulates quads with UVs and per-vertex custom normals into one mesh."""

    def __init__(self, name: str):
        self.name = name
        self.bm = bmesh.new()
        self.uv = self.bm.loops.layers.uv.new("UVMap")
        self.normals: dict[int, Vector] = {}
        self.material_of: list[int] = []

    def quad(self, corners: list[Vector], uvs: list[tuple[float, float]], normals: list[Vector], mat: int) -> None:
        verts = [self.bm.verts.new(c) for c in corners]
        face = self.bm.faces.new(verts)
        face.material_index = mat
        for loop, uv in zip(face.loops, uvs):
            loop[self.uv].uv = uv
        self.bm.verts.index_update()
        for v, n in zip(verts, normals):
            self.normals[v.index] = n.normalized()

    def strip(self, spine: list[Vector], widths: list[Vector], normals: list[Vector], mat: int,
              u0: float = 0.0, u1: float = 1.0) -> None:
        """Ribbon along spine points; widths are half-width vectors, v runs base->tip."""
        n = len(spine) - 1
        for i in range(n):
            a, b = spine[i], spine[i + 1]
            wa, wb = widths[i], widths[i + 1]
            va, vb = i / n, (i + 1) / n
            self.quad([a - wa, a + wa, b + wb, b - wb], [(u0, va), (u1, va), (u1, vb), (u0, vb)],
                      [normals[i], normals[i], normals[i + 1], normals[i + 1]], mat)

    def finish(self, materials: list[bpy.types.Material]) -> bpy.types.Object:
        mesh = bpy.data.meshes.new(self.name)
        self.bm.verts.index_update()
        self.bm.to_mesh(mesh)
        self.bm.free()
        for mat in materials:
            mesh.materials.append(mat)
        for poly in mesh.polygons:
            poly.use_smooth = True
        mesh.normals_split_custom_set_from_vertices([self.normals[i] for i in range(len(mesh.vertices))])
        obj = bpy.data.objects.new(self.name, mesh)
        bpy.context.collection.objects.link(obj)
        return obj


def fern(src: Path, rng: random.Random) -> bpy.types.Object:
    b = Builder("fern")
    fronds = 11
    for f in range(fronds):
        yaw = f / fronds * math.tau + rng.uniform(-0.25, 0.25)
        heading = Vector((math.cos(yaw), math.sin(yaw), 0.0))
        side = Vector((-heading.y, heading.x, 0.0))
        length = rng.uniform(0.75, 1.0)
        elevation = rng.uniform(0.95, 1.3)
        spine, widths, normals = [], [], []
        p = Vector((0.0, 0.0, 0.0))
        segments = 8
        for i in range(segments + 1):
            s = i / segments
            spine.append(p.copy())
            # Arches up from the crown, then droops toward the tip.
            angle = elevation - 1.55 * s ** 1.3
            step = length / segments
            p = p + (heading * math.cos(angle) + Vector((0, 0, 1)) * math.sin(angle)) * step
            twist = 0.25 * s
            widths.append((side * math.cos(twist) + Vector((0, 0, 1)) * math.sin(twist)) * 0.22 * length)
            normals.append(Vector((0, 0, 1)) * 0.75 + heading * 0.25)
        b.strip(spine, widths, normals, 0)
    return b.finish([material("fern", src / "fern_frond.png")])


def crown(name: str, src: Path, texture: str, rng: random.Random, centre: Vector, radii: Vector,
          cards: int, card_size: float, stems: int, stem_top: float, lobes: int) -> bpy.types.Object:
    """Leafy crown built from overlapping lobes that reach the ground (painted shrubs
    are lumpy masses, not a lollipop on stems)."""
    b = Builder(name)
    up = Vector((0, 0, 1))
    shells = [(centre, radii)]
    for _ in range(lobes):
        yaw = rng.uniform(0, math.tau)
        off = Vector((math.cos(yaw) * radii.x, math.sin(yaw) * radii.y, 0)) * rng.uniform(0.45, 0.75)
        scale = rng.uniform(0.5, 0.75)
        lobe_centre = centre + off + Vector((0, 0, rng.uniform(-0.35, 0.15) * radii.z))
        shells.append((lobe_centre, radii * scale))
    weights = [r.x * r.y for _, r in shells]
    for _ in range(cards):
        c, r_shell = rng.choices(shells, weights)[0]
        z = rng.uniform(-0.7, 1.0)
        phi = rng.uniform(0, math.tau)
        rr = math.sqrt(max(0.0, 1.0 - z * z))
        d = Vector((rr * math.cos(phi), rr * math.sin(phi), z))
        pos = c + Vector((d.x * r_shell.x, d.y * r_shell.y, d.z * r_shell.z)) * rng.uniform(0.7, 1.0)
        pos.z = max(pos.z, card_size * 0.3)
        normal = Vector((d.x / r_shell.x, d.y / r_shell.y, d.z / r_shell.z)).normalized()
        tangent = normal.cross(up if abs(normal.z) < 0.95 else Vector((1, 0, 0))).normalized()
        tangent = Matrix.Rotation(rng.uniform(0, math.tau), 3, normal) @ tangent
        bitangent = normal.cross(tangent).normalized()
        h = card_size * rng.uniform(0.8, 1.2) * 0.5
        corners = [pos - tangent * h - bitangent * h, pos + tangent * h - bitangent * h,
                   pos + tangent * h + bitangent * h, pos - tangent * h + bitangent * h]
        # Normals blend the lobe's and the whole crown's outward direction: lumps
        # read, but the crown still shades as one soft mass.
        normals = []
        for corner in corners:
            local = ((corner - c) * Vector((1 / r_shell.x, 1 / r_shell.y, 1 / r_shell.z))).normalized()
            whole = ((corner - centre) * Vector((1 / radii.x, 1 / radii.y, 1 / radii.z))).normalized()
            normals.append(local * 0.45 + whole * 0.55)
        b.quad(corners, [(0, 0), (1, 0), (1, 1), (0, 1)], normals, 0)
    for _ in range(stems):
        yaw = rng.uniform(0, math.tau)
        lean = Vector((math.cos(yaw), math.sin(yaw), 0)) * rng.uniform(0.05, 0.25)
        top = Vector((lean.x, lean.y, stem_top * rng.uniform(0.75, 1.0)))
        spine = [Vector((0, 0, 0)), top * 0.5 + lean * 0.3, top]
        for k in range(2):
            side = Vector((math.cos(yaw + k * math.pi / 2 + math.pi / 2), math.sin(yaw + k * math.pi / 2 + math.pi / 2), 0))
            widths = [side * 0.03, side * 0.022, side * 0.012]
            normals = [up * 0.5 + side.cross(up).normalized() * 0.5] * 3
            b.strip(spine, widths, normals, 1)
    return b.finish([material(name, src / texture), material(name + "_bark", src / "bark.png")])


def crossed(name: str, src: Path, texture: str, rng: random.Random, planes: int, width: float,
            height: float, splay: float) -> bpy.types.Object:
    b = Builder(name)
    for k in range(planes):
        yaw = k / planes * math.pi + rng.uniform(-0.2, 0.2)
        across = Vector((math.cos(yaw), math.sin(yaw), 0))
        out = Vector((-across.y, across.x, 0))
        tilt = out * splay * (1 if k % 2 else -1)
        spine = [Vector((0, 0, height * t)) + tilt * t for t in (0.0, 0.34, 0.67, 1.0)]
        widths = [across * width * 0.5] * 4
        normals = [Vector((0, 0, 1)) * 0.7 + out * 0.3] * 4
        b.strip(spine, widths, normals, 0)
    return b.finish([material(name, src / texture)])


def main() -> int:
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    src = Path(argv[0])
    out = Path(argv[1])
    out.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    builders = {
        "fern": lambda r: fern(src, r),
        "shrub": lambda r: crown("shrub", src, "shrub_leaves.png", r, Vector((0, 0, 0.5)), Vector((0.5, 0.5, 0.42)),
                                 cards=70, card_size=0.4, stems=4, stem_top=0.45, lobes=4),
        "bush": lambda r: crown("bush", src, "bush_leaves.png", r, Vector((0, 0, 0.4)), Vector((0.55, 0.55, 0.4)),
                                cards=80, card_size=0.42, stems=2, stem_top=0.25, lobes=5),
        "reeds": lambda r: crossed("reeds", src, "reeds.png", r, planes=4, width=0.55, height=1.0, splay=0.06),
        "grass_clump": lambda r: crossed("grass_clump", src, "grass_clump.png", r, planes=3, width=0.9, height=0.9,
                                         splay=0.12),
    }
    for index, (name, build) in enumerate(builders.items()):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        obj = build(random.Random(SEED + index))
        obj.select_set(True)
        bpy.context.view_layer.objects.active = obj
        tris = sum(len(p.vertices) - 2 for p in obj.data.polygons)
        path = out / f"{name}.glb"
        bpy.ops.export_scene.gltf(filepath=str(path), export_format="GLB", use_selection=True,
                                  export_normals=True, export_texcoords=True, export_apply=True,
                                  export_image_format="AUTO")
        print(f"[FLORA] {name}: {tris} tris -> {path}")
    return 0


if __name__ == "__main__":
    main()
