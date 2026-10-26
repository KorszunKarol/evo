"""Build the first reusable wetland prop library for the Godot viewer.

This is an asset source, not runtime game logic. Each output is a standalone
GLB that can later be replaced by a hand-authored model without changing the
renderer contract.
"""

from __future__ import annotations

import argparse
import math
import sys
from pathlib import Path

import bpy
from mathutils import Vector


def material(name: str, color: tuple[float, float, float], roughness: float = 0.82) -> bpy.types.Material:
    mat = bpy.data.materials.new(name)
    mat.diffuse_color = (*color, 1.0)
    mat.use_nodes = True
    principled = mat.node_tree.nodes.get("Principled BSDF")
    principled.inputs["Base Color"].default_value = (*color, 1.0)
    principled.inputs["Roughness"].default_value = roughness
    principled.inputs["Specular"].default_value = 0.22
    return mat


def clear() -> None:
    bpy.ops.object.select_all(action="SELECT")
    bpy.ops.object.delete(use_global=False)
    for datablocks in (bpy.data.meshes, bpy.data.curves, bpy.data.materials, bpy.data.cameras, bpy.data.lights):
        for block in list(datablocks):
            if block.users == 0:
                datablocks.remove(block)


def smooth(obj: bpy.types.Object) -> None:
    if obj.type != "MESH":
        return
    for polygon in obj.data.polygons:
        polygon.use_smooth = True


def apply_material(obj: bpy.types.Object, mat: bpy.types.Material) -> None:
    obj.data.materials.append(mat)


def add_uv_sphere(name: str, location: tuple[float, float, float], scale: tuple[float, float, float], mat: bpy.types.Material, segments: int = 16, rings: int = 10) -> bpy.types.Object:
    bpy.ops.mesh.primitive_uv_sphere_add(segments=segments, ring_count=rings, location=location)
    obj = bpy.context.object
    obj.name = name
    obj.scale = scale
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    smooth(obj)
    apply_material(obj, mat)
    return obj


def add_ico(name: str, location: tuple[float, float, float], scale: tuple[float, float, float], mat: bpy.types.Material) -> bpy.types.Object:
    bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=2, radius=1.0, location=location)
    obj = bpy.context.object
    obj.name = name
    obj.scale = scale
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    apply_material(obj, mat)
    bevel = obj.modifiers.new("soft edges", "BEVEL")
    bevel.width = 0.035
    bevel.segments = 2
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.modifier_apply(modifier=bevel.name)
    return obj


def add_cylinder(name: str, location: tuple[float, float, float], radius: float, depth: float, mat: bpy.types.Material, rotation: tuple[float, float, float] = (0.0, 0.0, 0.0), vertices: int = 12) -> bpy.types.Object:
    bpy.ops.mesh.primitive_cylinder_add(vertices=vertices, radius=radius, depth=depth, location=location, rotation=rotation)
    obj = bpy.context.object
    obj.name = name
    apply_material(obj, mat)
    bevel = obj.modifiers.new("rounded edges", "BEVEL")
    bevel.width = radius * 0.16
    bevel.segments = 2
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.modifier_apply(modifier=bevel.name)
    smooth(obj)
    return obj


def join(objects: list[bpy.types.Object], name: str) -> bpy.types.Object:
    bpy.ops.object.select_all(action="DESELECT")
    for obj in objects:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = objects[0]
    bpy.ops.object.join()
    objects[0].name = name
    return objects[0]


def export(path: Path, root: bpy.types.Object) -> None:
    bpy.ops.object.select_all(action="DESELECT")
    root.select_set(True)
    bpy.context.view_layer.objects.active = root
    path.parent.mkdir(parents=True, exist_ok=True)
    bpy.ops.export_scene.gltf(filepath=str(path), export_format="GLB", use_selection=True, export_apply=True)


def grass(path: Path) -> None:
    clear()
    green = material("grass blades", (0.17, 0.34, 0.075), 0.9)
    gold = material("dry blade tips", (0.38, 0.43, 0.12), 0.88)
    parts: list[bpy.types.Object] = []
    for i in range(9):
        angle = i * math.tau / 9.0
        radius = 0.11 + (i % 3) * 0.035
        x, z = math.cos(angle) * radius, math.sin(angle) * radius
        blade = add_cylinder("blade", (x, 0.44 + (i % 3) * 0.055, z), 0.028, 0.92 + (i % 2) * 0.18, green if i % 4 else gold, rotation=(0.10 * math.sin(angle), 0.0, -0.10 * math.cos(angle)), vertices=8)
        parts.append(blade)
    root = join(parts, "GrassTuft_A")
    export(path, root)


def reeds(path: Path) -> None:
    clear()
    stem_mat = material("reed stems", (0.20, 0.31, 0.075), 0.9)
    leaf_mat = material("reed leaves", (0.27, 0.40, 0.09), 0.86)
    parts: list[bpy.types.Object] = []
    for i in range(7):
        angle = i * math.tau / 7.0
        radius = 0.10 + (i % 2) * 0.08
        x, z = math.cos(angle) * radius, math.sin(angle) * radius
        stem = add_cylinder("reed stem", (x, 0.70, z), 0.022, 1.45 + (i % 3) * 0.18, stem_mat, vertices=8)
        parts.append(stem)
        leaf = add_uv_sphere("reed leaf", (x + math.cos(angle) * 0.09, 0.83, z + math.sin(angle) * 0.09), (0.045, 0.34, 0.09), leaf_mat, segments=10, rings=6)
        leaf.rotation_euler = (0.0, angle, 0.30 * math.cos(angle))
        parts.append(leaf)
    root = join(parts, "ReedCluster_A")
    export(path, root)


def shrub(path: Path) -> None:
    clear()
    dark = material("shrub shadow leaves", (0.075, 0.20, 0.045), 0.88)
    light = material("shrub leaves", (0.18, 0.38, 0.07), 0.84)
    stem_mat = material("shrub stems", (0.16, 0.12, 0.045), 0.95)
    parts: list[bpy.types.Object] = [add_cylinder("shrub stem", (0.0, 0.32, 0.0), 0.08, 0.64, stem_mat, vertices=10)]
    for i in range(7):
        angle = i * math.tau / 7.0
        r = 0.20 + (i % 2) * 0.06
        parts.append(add_uv_sphere("leaf cluster", (math.cos(angle) * r, 0.42 + (i % 3) * 0.12, math.sin(angle) * r), (0.25, 0.18, 0.20), light if i % 3 else dark))
    parts.append(add_uv_sphere("crown", (0.0, 0.80, 0.0), (0.32, 0.23, 0.28), light))
    root = join(parts, "Shrub_A")
    export(path, root)


def rock(path: Path) -> None:
    clear()
    stone = material("warm river stone", (0.30, 0.29, 0.24), 0.96)
    moss = material("moss cap", (0.18, 0.25, 0.08), 0.93)
    parts = [add_ico("stone body", (0.0, 0.28, 0.0), (0.52, 0.32, 0.40), stone), add_uv_sphere("moss cap", (-0.05, 0.47, -0.02), (0.27, 0.08, 0.24), moss, segments=12, rings=6)]
    root = join(parts, "RiverRock_A")
    export(path, root)


def log(path: Path) -> None:
    clear()
    bark = material("wet bark", (0.18, 0.095, 0.035), 0.96)
    moss = material("log moss", (0.14, 0.25, 0.055), 0.92)
    parts = [add_cylinder("fallen trunk", (0.0, 0.26, 0.0), 0.18, 1.35, bark, rotation=(0.0, math.radians(90.0), math.radians(7.0)), vertices=14)]
    parts.append(add_uv_sphere("moss strip", (0.0, 0.40, -0.02), (0.48, 0.05, 0.12), moss, segments=12, rings=6))
    parts.append(add_cylinder("branch", (0.42, 0.43, 0.04), 0.07, 0.52, bark, rotation=(0.0, math.radians(68.0), math.radians(-20.0)), vertices=10))
    root = join(parts, "FallenLog_A")
    export(path, root)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path, default=Path("game/assets/generated/environment"))
    # Blender keeps its own flags in sys.argv when it executes a Python file.
    # The separator is the only reliable boundary between Blender and us.
    blender_args = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    args = parser.parse_args(blender_args)
    out = args.output.resolve()
    grass(out / "grass_tuft_a.glb")
    reeds(out / "reeds_a.glb")
    shrub(out / "shrub_a.glb")
    rock(out / "river_rock_a.glb")
    log(out / "fallen_log_a.glb")
    print(f"generated wetland asset library in {out}")


if __name__ == "__main__":
    main()
