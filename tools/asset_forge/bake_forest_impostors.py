"""Bake distant-tree impostors from the full authored Poly Haven trees.

Run Blender 3.6+ with the original forest scene and -- OUTPUT_DIRECTORY.
These are distant LODs; the near shoreline retains three-dimensional assets.
"""
import bpy
import sys
import math
from pathlib import Path
from mathutils import Vector

output = Path(sys.argv[sys.argv.index('--') + 1]); output.mkdir(parents=True, exist_ok=True)
source_scene = bpy.context.scene
scene = bpy.data.scenes.new('Distant tree bake'); bpy.context.window.scene = scene
for old in list(bpy.data.scenes):
    if old != scene: bpy.data.scenes.remove(old)
scene.render.engine = 'BLENDER_EEVEE'
scene.eevee.taa_render_samples = 64
scene.eevee.use_gtao = True
scene.render.resolution_x = 1024
scene.render.resolution_y = 2048
scene.render.resolution_percentage = 100
scene.render.film_transparent = True
scene.render.image_settings.file_format = 'PNG'
scene.render.image_settings.color_mode = 'RGBA'
scene.view_settings.view_transform = 'Standard'
scene.view_settings.look = 'Medium High Contrast'
scene.world = bpy.data.worlds.new('Diffuse forest daylight')
scene.world.use_nodes = True
scene.world.node_tree.nodes['Background'].inputs['Color'].default_value = (0.65,0.72,0.8,1)
scene.world.node_tree.nodes['Background'].inputs['Strength'].default_value = 0.65
light_data = bpy.data.lights.new('Overcast key', 'AREA'); light_data.energy = 16000; light_data.size = 25
light = bpy.data.objects.new('Overcast key',light_data); scene.collection.objects.link(light)
light.location = (8,-12,25); light.rotation_euler = (Vector((0,0,10))-light.location).to_track_quat('-Z','Y').to_euler()
camera_data = bpy.data.cameras.new('Impostor camera');camera_data.type='ORTHO'
camera = bpy.data.objects.new('Impostor camera',camera_data);scene.collection.objects.link(camera);scene.camera=camera
report=[]
for name in ['silver_fir_01','pine_01']:
    source = bpy.data.objects[name]
    obj=source.copy();obj.data=source.data.copy();scene.collection.objects.link(obj)
    obj.location=(0,0,0);obj.hide_set(False);obj.hide_render=False
    bpy.context.view_layer.update()
    bounds=[obj.matrix_world@Vector(v) for v in obj.bound_box]
    lo=Vector(tuple(min(v[i] for v in bounds) for i in range(3)))
    hi=Vector(tuple(max(v[i] for v in bounds) for i in range(3)))
    center=(lo+hi)*0.5
    height=hi.z-lo.z
    camera_data.ortho_scale=height*1.08
    for angle in range(4):
        theta=angle*math.pi/2
        camera.location=center+Vector((math.sin(theta)*35,-math.cos(theta)*35,0))
        camera.rotation_euler=(center-camera.location).to_track_quat('-Z','Y').to_euler()
        scene.render.filepath=str(output/f'{name}_{angle}.png')
        bpy.ops.render.render(write_still=True)
        print('BAKED',name,angle,flush=True)
    report.append({'name':name,'height':height*1.08,'width':height*1.08*0.5})
    bpy.data.objects.remove(obj,do_unlink=True)
import json
(output/'impostors.json').write_text(json.dumps(report,indent=2))
