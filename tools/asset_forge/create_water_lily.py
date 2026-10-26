"""Create editable, textured floating lily clumps. Blender 3.6+.
Usage: blender -b --python create_water_lily.py -- OUTPUT_DIR SOURCE_DIR
Original project asset (CC0); metre units, grounded origin, Godot Y-up GLB.
"""
import math
import sys
from pathlib import Path
import bpy
import numpy as np
from mathutils import Vector

output, source = [Path(p) for p in sys.argv[sys.argv.index('--') + 1:]]
output.mkdir(parents=True, exist_ok=True)
source.mkdir(parents=True, exist_ok=True)
bpy.ops.object.select_all(action='SELECT')
bpy.ops.object.delete(use_global=False)
size = 1024
y, x = np.mgrid[0:size, 0:size].astype(np.float32)
x = x / (size - 1) * 2 - 1
y = y / (size - 1) * 2 - 1
radius = np.sqrt(x*x+y*y)
angle = np.arctan2(y,x)
# Fine branching vascular detail, broad mottling, and waxy margins are baked
# into portable textures instead of depending on Blender procedural nodes.
veins = np.exp(-np.square(np.sin(angle*6.0 + radius*.28) * radius * 65.0))
minor = np.exp(-np.square(np.sin(radius*70.0 + angle*9.0)*14.0)) * .18
noise = (np.sin(x*32+y*13)*np.cos(y*43-x*7)+np.sin(x*103+y*79)*.24)*.025
edge = np.clip((radius-.78)*4,0,1)
albedo = np.zeros((size,size,4),dtype=np.float32)
base = np.array([.105,.255,.055],dtype=np.float32)
albedo[:,:,:3] = np.clip(base + noise[:,:,None] + veins[:,:,None]*np.array([.045,.055,.01]) + minor[:,:,None]*.025 - edge[:,:,None]*np.array([.018,.038,.004]),0,1)
albedo[:,:,3]=1
relief = veins*.035 + minor*.016 + noise*.01
gy,gx=np.gradient(relief)
normal=np.stack([-gx*9,-gy*9,np.ones_like(gx)],axis=-1)
normal/=np.linalg.norm(normal,axis=-1)[:,:,None]
normal=(normal*.5+.5)
normal=np.concatenate([normal,np.ones((size,size,1),dtype=np.float32)],axis=-1)
def image(name,pixels):
    img=bpy.data.images.new(name,width=size,height=size,alpha=True)
    img.pixels.foreach_set(pixels.ravel())
    img.filepath_raw=str(output/(name+'.png'))
    img.file_format='PNG';img.save()
    return img
color_img=image('lily_albedo',albedo)
normal_img=image('lily_normal',normal)
try: normal_img.colorspace_settings.name='Non-Color'
except TypeError: normal_img.colorspace_settings.name='Linear'
mat=bpy.data.materials.new('Waxy lily leaf');mat.use_nodes=True
bsdf=mat.node_tree.nodes.get('Principled BSDF');bsdf.inputs['Roughness'].default_value=.38
tex=mat.node_tree.nodes.new('ShaderNodeTexImage');tex.image=color_img
mat.node_tree.links.new(tex.outputs['Color'],bsdf.inputs['Base Color'])
ntex=mat.node_tree.nodes.new('ShaderNodeTexImage');ntex.image=normal_img
nmap=mat.node_tree.nodes.new('ShaderNodeNormalMap')
mat.node_tree.links.new(ntex.outputs['Color'],nmap.inputs['Color'])
mat.node_tree.links.new(nmap.outputs['Normal'],bsdf.inputs['Normal'])
leaves=[]
for index,(cx,cy,scale,yaw) in enumerate([(-.25,-.13,.31,.4),(.22,-.06,.27,2.0),(-.02,.28,.25,-1.1),(.35,.3,.16,.9)]):
    verts=[];uv=[];faces=[]
    segments=64;rings=12
    for ring in range(rings+1):
        r=max(.002,ring/rings)
        for step in range(segments+1):
            a=.16+(math.tau-.32)*step/segments
            outline=1-.12*math.cos(a)-.04*math.cos(3*a+.8*index)
            outline*=1+.025*math.sin(11*a+index)+.012*math.sin(23*a+.3)
            px=math.cos(a)*r*outline;py=math.sin(a)*r*outline*.88
            z=.017*r**8+.008*math.sin(2*a+index)*r*r+.0015*(math.cos(a*6+r*.28)**32)*r
            verts.append((cx+scale*(px*math.cos(yaw)-py*math.sin(yaw)),cy+scale*(px*math.sin(yaw)+py*math.cos(yaw)),.007*index+z))
            uv.append((px*.43+.5,py*.43+.5))
    for ring in range(rings):
        for step in range(segments):
            a=ring*(segments+1)+step;b=a+segments+1
            faces.append((a,a+1,b+1,b))
    mesh=bpy.data.meshes.new('Curved vascular leaf');mesh.from_pydata(verts,[],faces);mesh.update()
    obj=bpy.data.objects.new('Lily pad %d'%index,mesh);bpy.context.collection.objects.link(obj)
    layer=mesh.uv_layers.new(name='UVMap')
    for polygon in mesh.polygons:
        polygon.use_smooth=True
        for loop in polygon.loop_indices:layer.data[loop].uv=uv[mesh.loops[loop].vertex_index]
    mesh.materials.append(mat)
    solid=obj.modifiers.new('Leaf rim thickness','SOLIDIFY');solid.thickness=.002
    leaves.append(obj)
bpy.ops.object.select_all(action='DESELECT')
for leaf in leaves:leaf.select_set(True)
bpy.context.view_layer.objects.active=leaves[0]
bpy.ops.object.join()
obj=bpy.context.object;obj.name='Water lily clump'
# Ground the group at its lowest surface point, preserving metre-scale detail.
lo=min(v.co.z for v in obj.data.vertices)
for v in obj.data.vertices:v.co.z-=lo
bpy.ops.export_scene.gltf(filepath=str(output/'water_lily.glb'),export_format='GLB',use_selection=True,export_yup=True)
bpy.ops.file.pack_all()
bpy.ops.wm.save_as_mainfile(filepath=str(source/'water_lily.blend'))
# A reproducible close preview for visual inspection.
world=bpy.context.scene.world or bpy.data.worlds.new('Soft daylight');bpy.context.scene.world=world
world.use_nodes=True;world.node_tree.nodes['Background'].inputs[0].default_value=(.42,.5,.58,1)
world.node_tree.nodes['Background'].inputs[1].default_value=.7
bpy.ops.object.light_add(type='AREA',location=(0,-1,3));bpy.context.object.data.energy=220;bpy.context.object.data.size=3
bpy.ops.object.camera_add(location=(1,-1.2,1.4));cam=bpy.context.object;cam.rotation_euler=(Vector((0,.1,0))-cam.location).to_track_quat('-Z','Y').to_euler();cam.data.lens=55
scene=bpy.context.scene;scene.camera=cam;scene.render.engine='BLENDER_EEVEE';scene.render.resolution_x=900;scene.render.resolution_y=700;scene.render.resolution_percentage=100
scene.render.image_settings.file_format='PNG';scene.render.filepath=str(source/'water_lily_preview.png');scene.render.film_transparent=True
bpy.ops.render.render(write_still=True)
