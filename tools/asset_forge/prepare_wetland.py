"""Adapt CC0 scans and author a botanical reed cluster; Blender Z-up, metres.

Run with Blender --background --python tools/asset_forge/prepare_wetland.py.
Editable packed .blend sources and runtime GLBs are produced together.
"""
import json
import math
import random
import sys
from pathlib import Path

import bpy
from mathutils import Vector

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from prepare_tree import prepare_tree

SOURCE = ROOT / "assets/source"
OUTPUT = ROOT / "game/assets/wetland"
REPORT = []


def clear():
    bpy.ops.object.select_all(action="SELECT")
    bpy.ops.object.delete(use_global=False)


def import_scan(name):
    clear()
    bpy.ops.import_scene.gltf(filepath=str(SOURCE / "polyhaven" / name / f"{name}.gltf"))
    return [obj for obj in bpy.context.scene.objects if obj.type == "MESH"]


def export(objects, name, target_height=None, triangles=None):
    # Give authored foliage a small physical edge. The folded leaf surfaces
    # carry the silhouette, while this thickness keeps them from reading as
    # paper cards under close lighting and gives shadows a believable edge.
    for obj in objects:
        label = obj.name.lower()
        if any(token in label for token in ("grass blade", "basal grass", "variant folded", "drooping basal", "fern leaflet", "lanceolate leaf")):
            bpy.context.view_layer.objects.active = obj
            modifier = obj.modifiers.new("Leaf edge thickness", "SOLIDIFY")
            modifier.thickness = 0.006 if "grass" in label or "lanceolate" in label else 0.004
            modifier.offset = 0.0
            bpy.ops.object.modifier_apply(modifier=modifier.name)
    bpy.ops.object.select_all(action="DESELECT")
    for obj in objects:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = objects[0]
    bpy.ops.object.join()
    root = bpy.context.object
    root.name = name
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    low = Vector(tuple(min(v.co[i] for v in root.data.vertices) for i in range(3)))
    high = Vector(tuple(max(v.co[i] for v in root.data.vertices) for i in range(3)))
    center = Vector(((low.x + high.x) / 2, (low.y + high.y) / 2, low.z))
    scale = target_height / (high.z - low.z) if target_height else 1.0
    for v in root.data.vertices:
        v.co = (v.co - center) * scale
    root.location = (0, 0, 0)
    root.data.calc_loop_triangles()
    if triangles and len(root.data.loop_triangles) > triangles:
        modifier = root.modifiers.new("Runtime silhouette reduction", "DECIMATE")
        modifier.ratio = triangles / len(root.data.loop_triangles)
        bpy.ops.object.modifier_apply(modifier=modifier.name)
    bottom = min(v.co.z for v in root.data.vertices)
    for v in root.data.vertices:
        v.co.z -= bottom
    for mat in root.data.materials:
        if mat:
            mat.use_backface_culling = False
            if mat.blend_method != "OPAQUE":
                mat.blend_method = "CLIP"
                mat.alpha_threshold = 0.4
    root.data.calc_loop_triangles()
    bounds = [tuple(min(v.co[i] for v in root.data.vertices) for i in range(3)), tuple(max(v.co[i] for v in root.data.vertices) for i in range(3))]
    REPORT.append({"name": name, "triangles": len(root.data.loop_triangles), "blender_bounds": bounds})
    OUTPUT.mkdir(parents=True, exist_ok=True)
    editable = SOURCE / "wetland" / f"{name}.blend"
    editable.parent.mkdir(parents=True, exist_ok=True)
    # Save only this asset, without unused source variants.
    for obj in list(bpy.context.scene.objects):
        if obj != root:
            bpy.data.objects.remove(obj, do_unlink=True)
    bpy.ops.outliner.orphans_purge(do_recursive=True)
    bpy.ops.file.pack_all()
    bpy.ops.wm.save_as_mainfile(filepath=str(editable), compress=True)
    bpy.ops.export_scene.gltf(filepath=str(OUTPUT / f"{name}.glb"), export_format="GLB", use_selection=True, export_apply=True)
    print("ASSET", REPORT[-1], flush=True)
    return root


def scanned_assets():
    # Retain a correctly separated scan variant for side-by-side art review.
    # Catalog files contain multiple plants arranged on a display grid.
    for source, name, height in [("grass_medium_01", "grass_scan", 0.66), ("fern_02", "fern_scan", 0.78)]:
        objects = import_scan(source)
        export([objects[0]], name, height)
    # The scanned grass and fern catalog meshes are useful references, but are
    # alpha-card silhouettes at runtime. Keep the scanned sources for license
    # provenance and use the authored folded-leaf meshes below for presentation.
    objects = import_scan("shrub_04")
    for obj in objects:
        # Source branch mesh coordinates include the catalog's display spacing.
        # Remove that spacing before composing a single botanical crown.
        low = Vector(tuple(min(v.co[i] for v in obj.data.vertices) for i in range(3)))
        high = Vector(tuple(max(v.co[i] for v in obj.data.vertices) for i in range(3)))
        center = Vector(((low.x + high.x) / 2, (low.y + high.y) / 2, low.z))
        for v in obj.data.vertices:
            v.co -= center
    # The source provides branches. Arrange them into an open, irregular bush,
    # retaining individual leaves and gaps rather than a solid crown.
    parts = []
    for i in range(6):
        obj = objects[i % len(objects)].copy()
        obj.data = obj.data.copy()
        bpy.context.collection.objects.link(obj)
        obj.location = (math.cos(i * 2.4) * 0.16, math.sin(i * 2.4) * 0.16, 0)
        obj.rotation_euler = (0.12 * math.sin(i), 0.2 * math.cos(i), i * 2.4)
        obj.scale *= 0.8 + (i % 3) * 0.12
        parts.append(obj)
    export(parts, "shrub_a", 1.35, 22000)
    for variant, height in [("a", 1.55), ("b", 1.15)]:
        objects = import_scan("wild_rooibos_bush")
        selected = next(obj for obj in objects if obj.name == f"wild_rooibos_bush_{variant}")
        export([selected], f"bush_{variant}", height, 16000)
    REPORT.append(prepare_tree())
    export(import_scan("rock_07"), "rock_a", 0.7, 8000)
    export(import_scan("dead_tree_trunk"), "fallen_log_a", None, 22000)


def folded_leaf(name, points, widths, mat):
    """Create a thin, folded leaf with a raised central vein."""
    verts = []
    for point, width in zip(points, widths):
        tangent = (points[min(len(points) - 1, len(verts) // 3 + 1)] - point).normalized()
        side = Vector((-tangent.y, tangent.x, 0))
        if side.length_squared < 0.001:
            side = Vector((1, 0, 0))
        side.normalize()
        ridge = point + Vector((0, 0, width * 0.18))
        verts.extend([tuple(point - side * width), tuple(ridge), tuple(point + side * width)])
    faces = []
    rows = len(points)
    for i in range(rows - 1):
        a = i * 3
        b = (i + 1) * 3
        faces.extend([(a, b, b + 1, a + 1), (a + 1, b + 1, b + 2, a + 2)])
    leaf = mesh(name, verts, faces, mat)
    uv = leaf.data.uv_layers.new(name="Leaf surface")
    for polygon in leaf.data.polygons:
        for loop_index in polygon.loop_indices:
            index = leaf.data.loops[loop_index].vertex_index
            uv.data[loop_index].uv = (float(index % 3) / 2, float(index // 3) / (rows - 1))
    return leaf


def authored_grass():
    clear()
    rng = random.Random(1187)
    mats = [
        leaf_material("Grass deep green", (0.17, 0.28, 0.065), 0.94),
        leaf_material("Grass fresh green", (0.25, 0.40, 0.105), 0.90),
        leaf_material("Grass sunlit blade", (0.34, 0.45, 0.13), 0.88),
        leaf_material("Grass dry blade", (0.43, 0.36, 0.14), 0.94),
    ]
    parts = []
    for i in range(34):
        angle = rng.random() * math.tau
        radius = rng.uniform(0.015, 0.34) * (0.72 + (i % 5) * 0.08)
        base = Vector((math.cos(angle) * radius, math.sin(angle) * radius, 0))
        height = rng.uniform(0.38, 0.92) * (1.08 if i < 5 else 1.0)
        lean = Vector((math.cos(angle) * rng.uniform(0.07, 0.24), math.sin(angle) * rng.uniform(0.07, 0.24), 0))
        curve = Vector((-lean.y, lean.x, 0)) * rng.uniform(-0.16, 0.16)
        points = [base + lean * (t / 5) ** 1.7 + curve * math.sin(math.pi * t / 5) + Vector((0, 0, height * t / 5)) for t in range(6)]
        widths = [rng.uniform(0.022, 0.035) * (1.0 - t / 5) for t in range(6)]
        widths[-1] = 0.0004
        parts.append(folded_leaf("Folded grass blade", points, widths, mats[i % 4]))
    # A small ring of broader basal leaves gives the clump a grounded silhouette.
    for i in range(8):
        angle = i * math.tau / 8.0 + 0.2
        base = Vector((math.cos(angle) * 0.07, math.sin(angle) * 0.07, 0.015))
        tip = base + Vector((math.cos(angle) * 0.42, math.sin(angle) * 0.42, 0.18 + 0.08 * (i % 3)))
        points = [base.lerp(tip, t / 4.0) + Vector((0, 0, 0.10 * math.sin(math.pi * t / 4.0))) for t in range(5)]
        widths = [0.045, 0.052, 0.045, 0.025, 0.003]
        parts.append(folded_leaf("Basal grass leaf", points, widths, mats[(i + 1) % 3]))
    export(parts, "grass_a", 0.52, 7000)

    # Two taller variants share the same authored construction with deterministic
    # seed changes, preserving silhouette variety without introducing new logic.
    for name, scale, seed in [("grass_b", 1.28, 1201), ("grass_c", 1.62, 1299)]:
        clear()
        rng = random.Random(seed)
        parts = []
        for i in range(40 if name == "grass_b" else 28):
            angle = rng.random() * math.tau
            radius = rng.uniform(0.01, 0.36)
            base = Vector((math.cos(angle) * radius, math.sin(angle) * radius, 0))
            height = rng.uniform(0.42, 0.88) * scale
            lean = Vector((math.cos(angle) * rng.uniform(0.14, 0.40), math.sin(angle) * rng.uniform(0.14, 0.40), 0))
            curve = Vector((-lean.y, lean.x, 0)) * rng.uniform(-0.19, 0.19)
            points = [base + lean * (t / 5) ** 1.8 + curve * math.sin(math.pi * t / 5) + Vector((0, 0, height * t / 5)) for t in range(6)]
            widths = [rng.uniform(0.022, 0.035) * (1 - t / 5) for t in range(6)]
            widths[-1] = 0.0004
            palette = 3 if i % 11 == 0 else ((i + seed) % 3)
            parts.append(folded_leaf("Variant folded blade", points, widths, mats[palette]))
        for i in range(7):
            angle = i * math.tau / 7.0 + 0.35
            base = Vector((math.cos(angle) * 0.06, math.sin(angle) * 0.06, 0.012))
            tip = base + Vector((math.cos(angle) * rng.uniform(0.34, 0.52), math.sin(angle) * rng.uniform(0.34, 0.52), rng.uniform(0.08, 0.22)))
            points = [base.lerp(tip, t / 4.0) + Vector((0, 0, 0.09 * math.sin(math.pi * t / 4.0))) for t in range(5)]
            parts.append(folded_leaf("Drooping basal blade", points, [0.05, 0.058, 0.048, 0.026, 0.003], mats[(i + 1) % 3]))
        export(parts, name, 0.52 * scale, 8500)


def authored_fern():
    clear()
    rng = random.Random(2404)
    greens = [
        leaf_material("Fern shadow green", (0.13, 0.25, 0.07), 0.93),
        leaf_material("Fern leaflet green", (0.21, 0.36, 0.095), 0.89),
        leaf_material("Fern new growth", (0.29, 0.43, 0.12), 0.86),
    ]
    rachis_mat = material("Fern rachis", (0.10, 0.18, 0.035), 0.93)
    parts = []
    for frond in range(12):
        angle = frond * math.tau / 12.0 + rng.uniform(-0.12, 0.12)
        direction = Vector((math.cos(angle), math.sin(angle), 0))
        height = rng.uniform(0.40, 0.78)
        length = rng.uniform(0.55, 0.92)
        points = []
        for k in range(9):
            t = k / 8.0
            droop = 0.28 if frond % 4 == 0 else 0.08
            points.append(direction * (length * t) + Vector((0, 0, height * (0.04 + math.sin(t * math.pi * 0.68)) - droop * t ** 3)))
        parts.append(tube("Fern arched rachis", points, [0.018 * (1 - 0.62 * t / 8) for t in range(9)], rachis_mat, 8))
        for k in range(1, 15):
            t = k / 16.0
            index = min(7, int(t * 8))
            center = points[index].lerp(points[index + 1], t * 8 - index)
            across = Vector((-direction.y, direction.x, 0))
            leaflet_len = (0.07 + 0.21 * math.sin(math.pi * t)) * rng.uniform(0.86, 1.12)
            for side_sign in (-1, 1):
                side = across * side_sign
                start = center - direction * 0.015
                end = start + side * leaflet_len + direction * 0.07 + Vector((0, 0, 0.025 + 0.03 * t))
                pts = [start.lerp(end, q / 8.0) + Vector((0, 0, 0.02 * math.sin(math.pi * q / 8.0))) for q in range(9)]
                widths = [0.005, 0.013, 0.020, 0.015, 0.021, 0.014, 0.015, 0.007, 0.0004]
                parts.append(folded_leaf("Individual fern leaflet", pts, widths, greens[(frond + k) % len(greens)]))
                parts.append(tube("Fern leaflet vein", [pts[1], pts[4], pts[7]], [0.003, 0.002, 0.0008], rachis_mat, 5))
    fern = export(parts, "fern_a", 0.78, 11000)
    # A wider, slightly less upright variant for placement diversity.
    fern.scale = (1.12, 1.12, 1.05)
    export([fern], "fern_b", 0.86, 11000)


def material(name, color, roughness=0.85):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    bsdf = mat.node_tree.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = (*color, 1)
    bsdf.inputs["Roughness"].default_value = roughness
    mat.diffuse_color = (*color, 1)
    return mat


def leaf_material(name, color, roughness=0.90):
    """Bake leaf pigmentation and veins into a portable glTF texture."""
    mat = material(name, color, roughness)
    image = bpy.data.images.new(name + " pigmentation", width=128, height=256)
    rng = random.Random(name)
    pixels = []
    for y in range(256):
        v = y / 255
        for x in range(128):
            u = x / 127
            midrib = math.exp(-((u - 0.5) * 50) ** 2)
            veins = max(0, math.cos(v * 95 - abs(u - 0.5) * 16)) ** 14
            fibers = 0.05 * math.sin(u * 235 + v * 8)
            mottling = 0.06 * math.sin(u * 22 + v * 33) * math.cos(v * 17)
            pigment = 0.76 + 0.22 * v + fibers + mottling + rng.uniform(-0.018, 0.018)
            edge = abs(u - 0.5) ** 5 * 5
            for c, base in enumerate(color):
                channel = base * pigment + midrib * (0.045 if c < 2 else 0.012) + veins * 0.016
                if c == 0:
                    channel += edge * 0.045
                pixels.append(max(0, min(1, channel)))
            pixels.append(1)
    image.pixels.foreach_set(pixels)
    image.pack()
    texture = mat.node_tree.nodes.new("ShaderNodeTexImage")
    texture.image = image
    bsdf = mat.node_tree.nodes.get("Principled BSDF")
    mat.node_tree.links.new(texture.outputs["Color"], bsdf.inputs["Base Color"])
    return mat


def mesh(name, verts, faces, mat):
    data = bpy.data.meshes.new(name)
    data.from_pydata(verts, [], faces)
    data.update()
    obj = bpy.data.objects.new(name, data)
    bpy.context.collection.objects.link(obj)
    data.materials.append(mat)
    for polygon in data.polygons:
        polygon.use_smooth = True
    return obj


def tube(name, points, radii, mat, sides=10):
    verts = []
    for point, radius in zip(points, radii):
        for j in range(sides):
            angle = j * math.tau / sides
            verts.append(tuple(point + Vector((math.cos(angle) * radius, math.sin(angle) * radius, 0))))
    faces = []
    for i in range(len(points) - 1):
        for j in range(sides):
            a = i * sides + j
            b = i * sides + (j + 1) % sides
            faces.append((a, b, b + sides, a + sides))
    faces.extend([tuple(reversed(range(sides))), tuple((len(points) - 1) * sides + j for j in range(sides))])
    return mesh(name, verts, faces, mat)


def reeds():
    clear()
    rng = random.Random(704)
    greens = [material("Reed leaf olive", (0.18, 0.27, 0.055)), material("Reed leaf sunlit", (0.29, 0.37, 0.095)), material("Reed dry edges", (0.40, 0.35, 0.17))]
    stem = material("Reed stem", (0.26, 0.32, 0.10))
    seed = material("Velvet seed head", (0.16, 0.095, 0.04), 1)
    joint = material("Stem joints", (0.35, 0.32, 0.14))
    parts = []
    for i in range(11):
        angle = i * 2.4
        radius = rng.uniform(0.04, 0.36)
        base = Vector((math.cos(angle) * radius, math.sin(angle) * radius, 0))
        height = rng.uniform(1.2, 2.1)
        lean = Vector((rng.uniform(-0.16, 0.16), rng.uniform(-0.16, 0.16), 0))
        points = [base + Vector((0, 0, height * t / 8)) + lean * (t / 8) ** 2 for t in range(9)]
        parts.append(tube("Tapered stalk", points, [0.018 * (1 - t / 12) for t in range(9)], stem))
        for j in range(5):
            start = base + Vector((0, 0, height * (0.12 + j * 0.135)))
            direction = Vector((math.cos(angle + j * 2.2), math.sin(angle + j * 2.2), 0))
            side = Vector((-direction.y, direction.x, 0))
            length = rng.uniform(0.48, 0.94)
            width = rng.uniform(0.018, 0.037)
            verts, faces = [], []
            for k in range(13):
                t = k / 12
                center = start + direction * length * t + Vector((0, 0, length * (0.85 * t - 0.70 * t * t)))
                w = width * math.sin(math.pi * (0.04 + 0.96 * t)) ** 0.7
                for v in [center - side * w, center + Vector((0, 0, w * 0.25)), center + side * w]:
                    verts.append(tuple(v))
                if k:
                    a = (k - 1) * 3
                    faces.extend([(a, a + 3, a + 4, a + 1), (a + 1, a + 4, a + 5, a + 2)])
            parts.append(mesh("Curved folded lanceolate leaf", verts, faces, greens[(i + j) % 3]))
            z = start.z
            parts.append(tube("Stalk node", [base + Vector((0, 0, z)), base + Vector((0, 0, z + 0.012))], [0.022, 0.020], joint))
        if i % 3 != 0:
            tip = points[-1]
            spike_height = rng.uniform(0.15, 0.24)
            radii = [0.010, 0.024, 0.028, 0.029, 0.028, 0.024, 0.006]
            parts.append(tube("Cattail seed head", [tip + Vector((0, 0, spike_height * j / 6)) for j in range(7)], radii, seed, 16))
            parts.append(tube("Seed head terminal", [tip + Vector((0, 0, spike_height)), tip + Vector((0, 0, spike_height + 0.09))], [0.004, 0.001], stem, 6))
    export(parts, "reeds_a")


if __name__ == "__main__":
    scanned_assets()
    authored_grass()
    authored_fern()
    reeds()
    (OUTPUT / "manifest.json").write_text(json.dumps(REPORT, indent=2) + "\n")
