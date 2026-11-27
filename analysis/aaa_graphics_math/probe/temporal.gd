extends CompositorEffect
# Timed single-view GPU path: march + wind reprojection at 1/4 in each axis,
# then depth-masked HDR composite. All RIDs below belong to the render thread.
var rd:RenderingDevice
var march_shader:RID
var blend_shader:RID
var march_pipe:RID
var blend_pipe:RID
var linear_sampler:RID
var repeat_sampler:RID
var weather:RID
var colours:Array[RID]=[]
var depths:Array[RID]=[]
var previous:=Transform3D()
var previous_proj:=Projection()
var index:=0
var sequence:=0
var kernel_ms:=PackedFloat64Array()

func _init() -> void:
	effect_callback_type=CompositorEffect.EFFECT_CALLBACK_TYPE_POST_SKY
	access_resolved_color=true
	access_resolved_depth=true

func compile(code:String) -> RID:
	var src:=RDShaderSource.new()
	src.source_compute=code
	var spirv:=rd.shader_compile_spirv_from_source(src)
	if not spirv.compile_error_compute.is_empty():
		push_error(spirv.compile_error_compute)
	return rd.shader_create_from_spirv(spirv)

func texture(fmt:int, size:Vector2i, bytes:Array[PackedByteArray]=[]) -> RID:
	var f:=RDTextureFormat.new()
	f.format=fmt
	f.width=size.x
	f.height=size.y
	f.usage_bits=RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT
	if bytes.is_empty():
		f.usage_bits|=RenderingDevice.TEXTURE_USAGE_STORAGE_BIT
	return rd.texture_create(f,RDTextureView.new(),bytes)

func uniform(slot:int,kind:int,ids:Array) -> RDUniform:
	var u:=RDUniform.new()
	u.uniform_type=kind
	u.binding=slot
	for id in ids:
		u.add_id(id)
	return u

func initialize(size:Vector2i) -> void:
	rd=RenderingServer.get_rendering_device()
	var march_src:=FileAccess.get_file_as_string("res://history.glsl.txt")
	var optics:=FileAccess.get_file_as_string("res://cloud.gdshaderinc")
	optics=optics.substr(optics.find("const float BASE"))
	var raymarch:=FileAccess.get_file_as_string("res://march.gdshaderinc")
	march_shader=compile(march_src.replace("// SHARED_OPTICS",optics).replace("// SHARED_MARCH",raymarch))
	blend_shader=compile(FileAccess.get_file_as_string("res://cloud_composite.glsl.txt"))
	march_pipe=rd.compute_pipeline_create(march_shader)
	blend_pipe=rd.compute_pipeline_create(blend_shader)
	var state:=RDSamplerState.new()
	state.mag_filter=RenderingDevice.SAMPLER_FILTER_LINEAR
	state.min_filter=RenderingDevice.SAMPLER_FILTER_LINEAR
	linear_sampler=rd.sampler_create(state)
	state.repeat_u=RenderingDevice.SAMPLER_REPEAT_MODE_REPEAT
	state.repeat_v=RenderingDevice.SAMPLER_REPEAT_MODE_REPEAT
	repeat_sampler=rd.sampler_create(state)
	weather=texture(RenderingDevice.DATA_FORMAT_R8G8_UNORM,Vector2i(256,256),[FileAccess.get_file_as_bytes("res://weather.rg8")])
	for side in 2:
		colours.append(texture(RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT,size))
		depths.append(texture(RenderingDevice.DATA_FORMAT_R16_SFLOAT,size))

func _render_callback(_kind:int,data:RenderData) -> void:
	var buffers:=data.get_render_scene_buffers() as RenderSceneBuffersRD
	var full:=buffers.get_internal_size()
	var size:=Vector2i(ceili(full.x/4.0),ceili(full.y/4.0))
	if not rd:
		initialize(size)
	var scene:=data.get_render_scene_data()
	var camera:=scene.get_cam_transform()
	var proj:=scene.get_cam_projection()
	# Interpolate texel-centre view rays using Godot's camera looking down local -Z.
	# Normal perspective fixture only. Use projection matrices for jittered/asymmetric views.
	var old:=1-index
	var data_f:=PackedFloat32Array()
	for xf in [camera,previous]:
		for axis in [xf.basis.x,xf.basis.y,xf.basis.z,xf.origin]:
			data_f.append_array(PackedFloat32Array([axis.x,axis.y,axis.z,0]))
	data_f.append_array(PackedFloat32Array([proj.x.x,proj.y.y,previous_proj.x.x,previous_proj.y.y]))
	data_f.append_array(PackedFloat32Array([sequence/90.0,float(sequence>0),fmod(.5+.61803398875*sequence,1),0]))
	var params:=rd.uniform_buffer_create(data_f.size()*4,data_f.to_byte_array())
	var sampler_kind:=RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE
	var image_kind:=RenderingDevice.UNIFORM_TYPE_IMAGE
	var history_set:=rd.uniform_set_create([
		uniform(0,sampler_kind,[repeat_sampler,weather]),
		uniform(1,sampler_kind,[linear_sampler,colours[old]]),
		uniform(2,sampler_kind,[linear_sampler,depths[old]]),
		uniform(3,image_kind,[colours[index]]),uniform(4,image_kind,[depths[index]]),
		uniform(5,RenderingDevice.UNIFORM_TYPE_UNIFORM_BUFFER,[params])
	],march_shader,0)
	var composite_set:=rd.uniform_set_create([
		uniform(0,sampler_kind,[linear_sampler,colours[index]]),
		uniform(1,sampler_kind,[linear_sampler,buffers.get_depth_layer(0)]),
		uniform(2,image_kind,[buffers.get_color_layer(0)])
	],blend_shader,0)
	if sequence>=48:
		var start_ns:=0
		for i in rd.get_captured_timestamps_count():
			var tag:=rd.get_captured_timestamp_name(i)
			if tag=="Biosphere clouds begin":
				start_ns=rd.get_captured_timestamp_gpu_time(i)
			elif tag=="Biosphere clouds end" and start_ns>0:
				kernel_ms.append((rd.get_captured_timestamp_gpu_time(i)-start_ns)*1e-6)
	rd.capture_timestamp("Biosphere clouds begin")
	var cmd:=rd.compute_list_begin()
	rd.compute_list_bind_compute_pipeline(cmd,march_pipe)
	rd.compute_list_bind_uniform_set(cmd,history_set,0)
	rd.compute_list_dispatch(cmd,ceili(size.x/8.0),ceili(size.y/8.0),1)
	rd.compute_list_add_barrier(cmd)
	rd.compute_list_bind_compute_pipeline(cmd,blend_pipe)
	rd.compute_list_bind_uniform_set(cmd,composite_set,0)
	rd.compute_list_dispatch(cmd,ceili(full.x/8.0),ceili(full.y/8.0),1)
	rd.compute_list_end()
	rd.capture_timestamp("Biosphere clouds end")
	for rid in [history_set,composite_set,params]:
		rd.free_rid(rid)
	previous=camera
	previous_proj=proj
	index=old
	sequence+=1

func release() -> void:
	if rd:
		kernel_ms.sort()
		if not kernel_ms.is_empty():
			print("HISTORY GPU bracket n=",kernel_ms.size()," median_ms=",kernel_ms[kernel_ms.size()/2]," p95_ms=",kernel_ms[ceili(.95*kernel_ms.size())-1])
		for rid in colours+depths+[weather,linear_sampler,repeat_sampler,march_pipe,blend_pipe,march_shader,blend_shader]:
			rd.free_rid(rid)
		rd=null
