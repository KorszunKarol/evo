"""Prepare the scanned tree without collapsing its leaf-card silhouettes.

Blender --background --python tools/asset_forge/prepare_tree.py
"""
import math
import json
from pathlib import Path

import bpy
import bmesh
from mathutils import Vector

ROOT = Path(__file__).resolve().parents[2]


def prepare_tree():
    bpy.ops.object.select_all(action="SELECT")
    bpy.ops.object.delete(use_global=False)
    source = ROOT / "assets/source/polyhaven/island_tree_01/island_tree_01.gltf"
    bpy.ops.import_scene.gltf(filepath=str(source))
    tree = bpy.data.objects["island_tree_01_LOD0"]
    for obj in list(bpy.context.scene.objects):
        if obj != tree:
            bpy.data.objects.remove(obj, do_unlink=True)
    bpy.context.view_layer.objects.active = tree
    tree.select_set(True)
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    low = Vector(tuple(min(v.co[i] for v in tree.data.vertices) for i in range(3)))
    high = Vector(tuple(max(v.co[i] for v in tree.data.vertices) for i in range(3)))
    center = Vector(((low.x + high.x) / 2, (low.y + high.y) / 2, low.z))
    scale = 5.2 / (high.z - low.z)
    for vertex in tree.data.vertices:
        vertex.co = (vertex.co - center) * scale
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.separate(type="MATERIAL")
    bpy.ops.object.mode_set(mode="OBJECT")

    for obj in list(bpy.context.scene.objects):
        bpy.ops.object.select_all(action="DESELECT")
        obj.select_set(True)
        bpy.context.view_layer.objects.active = obj
        obj.data.calc_loop_triangles()
        before = len(obj.data.loop_triangles)
        is_leaf = obj.data.materials[0].name.endswith("_leaves")
        if is_leaf:
            # Planar dissolve removes internal tessellation while preserving
            # disconnected leaf silhouettes and texture boundaries.
            modifier = obj.modifiers.new("Planar leaf tessellation", "DECIMATE")
            modifier.decimate_type = "DISSOLVE"
            modifier.angle_limit = math.radians(35)
            modifier.delimit = {"UV"}
        else:
            modifier = obj.modifiers.new("Bark silhouette reduction", "DECIMATE")
            modifier.ratio = min(1.0, (6000 if "branches" in obj.data.materials[0].name else 4000) / before)
        bpy.ops.object.modifier_apply(modifier=modifier.name)
        if is_leaf:
            foliage = bmesh.new()
            foliage.from_mesh(obj.data)
            visited = set()
            leaf_count = 0
            for vertex in foliage.verts:
                if vertex in visited:
                    continue
                pending = [vertex]
                visited.add(vertex)
                leaf = []
                while pending:
                    current = pending.pop()
                    leaf.append(current)
                    for edge in current.link_edges:
                        neighbor = edge.other_vert(current)
                        if neighbor not in visited:
                            visited.add(neighbor)
                            pending.append(neighbor)
                center = sum((v.co for v in leaf), Vector()) / len(leaf)
                for v in leaf:
                    v.co = center + (v.co - center) * 1.8
                leaf_count += 1
            foliage.to_mesh(obj.data)
            foliage.free()
            obj.data.calc_loop_triangles()
            modifier = obj.modifiers.new("Leaf runtime reduction", "DECIMATE")
            modifier.ratio = min(1.0, 90000 / len(obj.data.loop_triangles))
            bpy.ops.object.modifier_apply(modifier=modifier.name)
            print("LEAF_COUNT", leaf_count, flush=True)
        obj.data.calc_loop_triangles()
        print("TREE_PART", obj.data.materials[0].name, before, len(obj.data.loop_triangles), flush=True)

    bpy.ops.object.select_all(action="SELECT")
    bpy.context.view_layer.objects.active = tree
    bpy.ops.object.join()
    tree = bpy.context.object
    tree.name = "tree_a"
    for mat in tree.data.materials:
        mat.use_backface_culling = not mat.name.endswith("_leaves")
    bpy.ops.outliner.orphans_purge(do_recursive=True)
    bpy.ops.file.pack_all()
    bpy.ops.wm.save_as_mainfile(filepath=str(ROOT / "assets/source/wetland/tree_a.blend"), compress=False)
    bpy.ops.export_scene.gltf(
        filepath=str(ROOT / "game/assets/wetland/tree_a.glb"),
        export_format="GLB", use_selection=True, export_apply=True,
    )
    tree.data.calc_loop_triangles()
    report = {
        "name": "tree_a",
        "triangles": len(tree.data.loop_triangles),
        "blender_bounds": [
            [min(v.co[i] for v in tree.data.vertices) for i in range(3)],
            [max(v.co[i] for v in tree.data.vertices) for i in range(3)],
        ],
    }
    manifest = ROOT / "game/assets/wetland/manifest.json"
    entries = json.loads(manifest.read_text()) if manifest.exists() else []
    entries = [entry for entry in entries if entry["name"] != "tree_a"]
    entries.append(report)
    manifest.write_text(json.dumps(entries, indent=2) + "\n")
    return report


if __name__ == "__main__":
    prepare_tree()
