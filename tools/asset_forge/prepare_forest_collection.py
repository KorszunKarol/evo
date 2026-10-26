"""Adapt the CC0 Poly Haven Pine Forest collection; run in Blender 3.6+.

Usage: blender -b source.blend --python this.py -- OUTPUT_DIRECTORY
The authored geometry is retained, instanced geometry is realized, materials
are reduced to portable glTF PBR, and each object receives a ground pivot.
"""
import bpy
import sys
import re
import numpy as np
from pathlib import Path
from mathutils import Vector

output = Path(sys.argv[sys.argv.index('--') + 1])
output.mkdir(parents=True, exist_ok=True)
source_textures = Path(bpy.data.filepath).parent / 'textures'
assets = ['grass_medium_01_mid_a_lod0', 'grass_medium_01_mid_b_lod0',
          'fern_02_b_lod0', 'fern_02_c_lod0', 'rock_moss_set_01_a_lod0',
          'rock_moss_set_01_c_lod0', 'dead_tree_lod1',
          'pine_sapling_small_a', 'fir_sapling_small_01', 'silver_fir_01', 'pine_01']
materials = {}

def texture(prefix, suffix, color=False):
    path = output / 'textures' / (prefix + suffix + '.png')
    if not path.exists():
        return None
    img = bpy.data.images.load(str(path), check_existing=True)
    img.colorspace_settings.name = 'sRGB' if color else 'Non-Color'
    return img

def portable_material(source):
    if source.name in materials:
        return materials[source.name]
    # Source image names, rather than material names, identify atlas families.
    images = [n.image for n in source.node_tree.nodes if n.type == 'TEX_IMAGE' and n.image]
    diffuse = next((i for i in images if '_diff.png' in i.name), None)
    prefix = diffuse.name.split('_diff.png')[0] if diffuse else re.sub(r'\.\d+$', '', source.name.removesuffix('_portable'))
    mat = bpy.data.materials.new(source.name + '_portable')
    mat.use_nodes = True
    nodes, links = mat.node_tree.nodes, mat.node_tree.links
    bsdf = nodes.get('Principled BSDF')
    bsdf.inputs['Roughness'].default_value = .85
    for suffix, socket, color in [('_diff', 'Base Color', True), ('_rough', 'Roughness', False), ('_alpha', 'Alpha', False)]:
        img = texture(prefix, suffix, color)
        if img:
            node = nodes.new('ShaderNodeTexImage'); node.image = img
            links.new(node.outputs['Color'], bsdf.inputs[socket])
            if suffix == '_alpha':
                mat.blend_method = 'CLIP'; mat.alpha_threshold = .4; mat.use_backface_culling = False
    img = texture(prefix, '_nor_gl')
    if img:
        node = nodes.new('ShaderNodeTexImage'); node.image = img
        normal = nodes.new('ShaderNodeNormalMap')
        links.new(node.outputs['Color'], normal.inputs['Color'])
        links.new(normal.outputs['Normal'], bsdf.inputs['Normal'])
    materials[source.name] = mat
    return mat

# Work in an empty scene: evaluating the complete source forest can consume
# tens of gigabytes even when the exporter has only one selected object.
bpy.context.window.scene = bpy.data.scenes.new('Portable forest collection')
for scene in list(bpy.data.scenes):
    if scene != bpy.context.scene: bpy.data.scenes.remove(scene)
exported = []
for name in assets:
    source = bpy.data.objects.get(name)
    if not source:
        print('MISSING', name, flush=True); continue
    obj = source.copy(); obj.data = source.data.copy()
    bpy.context.scene.collection.objects.link(obj)
    obj.hide_set(False); obj.hide_viewport = False; obj.hide_render = False
    # Geometry Nodes outputs contain branches/twigs as instances.
    for modifier in obj.modifiers:
        if modifier.type == 'NODES':
            modifier.node_group = modifier.node_group.copy()
            tree = modifier.node_group
            out = next(n for n in tree.nodes if n.type == 'GROUP_OUTPUT' and n.is_active_output)
            socket = out.inputs.get('Geometry')
            if socket and socket.is_linked:
                upstream = socket.links[0].from_socket
                realize = tree.nodes.new('GeometryNodeRealizeInstances')
                tree.links.new(upstream, realize.inputs[0]); tree.links.new(realize.outputs[0], socket)
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True); bpy.context.view_layer.objects.active = obj
    bpy.ops.object.convert(target='MESH')
    # Mature source trees are offline-render assets (millions of vertices).
    # Keep an editable reduction modifier and export its evaluated mesh.
    if len(obj.data.vertices) > 500000 and '--keep-geometry' not in sys.argv:
        reduction = obj.modifiers.new('Realtime tree LOD', 'DECIMATE')
        reduction.ratio = 0.20
        bpy.ops.object.modifier_apply(modifier=reduction.name)
    # Bake source transforms first; source catalog positions are discarded.
    obj.location = Vector((0, 0, 0))
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    lo = Vector((min(v.co.x for v in obj.data.vertices), min(v.co.y for v in obj.data.vertices), min(v.co.z for v in obj.data.vertices)))
    hi = Vector((max(v.co.x for v in obj.data.vertices), max(v.co.y for v in obj.data.vertices), max(v.co.z for v in obj.data.vertices)))
    pivot = Vector(((lo.x + hi.x)/2, (lo.y + hi.y)/2, lo.z))
    for vertex in obj.data.vertices: vertex.co -= pivot
    for i, mat in enumerate(obj.data.materials):
        if mat: obj.data.materials[i] = portable_material(mat)
    # The source GN trees carry their authoritative UVMap as a vector
    # attribute, alongside an unrelated UVMap.001 layer. Export the former.
    attr = obj.data.attributes.get('UVMap')
    if attr and attr.domain == 'CORNER' and attr.data_type == 'FLOAT_VECTOR':
        coordinates = np.empty(len(attr.data) * 3, dtype=np.float32)
        attr.data.foreach_get('vector', coordinates)
        for layer in list(obj.data.uv_layers): obj.data.uv_layers.remove(layer)
        obj.data.attributes.remove(attr)
        uv = obj.data.uv_layers.new(name='UVMap')
        uv.data.foreach_set('uv', coordinates.reshape(-1, 3)[:, :2].copy().ravel())
        uv.active_render = True
    obj.name = name
    print('EXPORT', name, len(obj.data.vertices), tuple(hi-lo), 'UV', list(obj.data.uv_layers.keys()), flush=True)
    bpy.ops.export_scene.gltf(filepath=str(output / (name + '.glb')), export_format='GLB', use_selection=True, use_active_scene=True, export_yup=True, export_materials='EXPORT')
    exported.append(obj)
    obj.hide_set(True)
# Preserve the adapted editable collection, not the enormous original scene.
for obj in list(bpy.data.objects):
    if obj not in exported: bpy.data.objects.remove(obj, do_unlink=True)
for obj in exported: obj.hide_set(False)
# The collection is portable and editable without the external download cache.
for datablocks in [bpy.data.meshes, bpy.data.materials, bpy.data.node_groups, bpy.data.images]:
    for block in datablocks: block.use_fake_user = False
bpy.ops.outliner.orphans_purge(do_recursive=True)
bpy.ops.wm.save_as_mainfile(filepath=str(output / 'forest_collection.blend'))
bpy.ops.file.make_paths_relative()
bpy.ops.wm.save_as_mainfile(filepath=str(output / 'forest_collection.blend'))
print('COLLECTION_COMPLETE', flush=True)
