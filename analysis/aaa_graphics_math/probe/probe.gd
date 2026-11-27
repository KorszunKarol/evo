extends Node3D

# One viewport, fixed internal resolution independent of the physical desktop/window.
const WARM := 48
const SAMPLES := 96
var view := SubViewport.new()
var env := Environment.new()
var cloud := ShaderMaterial.new()
var blade := ShaderMaterial.new()
var plain := ShaderMaterial.new()
var meadow := MultiMeshInstance3D.new()
var ground := MeshInstance3D.new()
var receiver := ShaderMaterial.new()
var history = preload("res://temporal.gd").new()
var coverage = preload("res://count_layers.gd").new()
var camera := Camera3D.new()
var modes := ["baseline", "cloud", "baseline", "meadow", "combined", "meadow", "cloud", "baseline", "floor", "weather", "floor", "temporal", "coverage"]
var block := 0
var frame := 0
var times := PackedFloat64Array()

func make_meadow() -> MultiMesh:
	var mesh := ArrayMesh.new()
	var a := []
	a.resize(Mesh.ARRAY_MAX)
	a[Mesh.ARRAY_VERTEX] = PackedVector3Array([Vector3(-0.016,0,0),Vector3(0.016,0,0),Vector3(-0.012,0.13,0),Vector3(0.012,0.13,0),Vector3(0,0.29,0)])
	a[Mesh.ARRAY_TEX_UV] = PackedVector2Array([Vector2.ZERO,Vector2.RIGHT,Vector2(0,0.45),Vector2(1,0.45),Vector2(0.5,1)])
	a[Mesh.ARRAY_INDEX] = PackedInt32Array([0,2,1,1,2,3,2,4,3])
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,a)
	blade.shader=load("res://blade.gdshader")
	mesh.surface_set_material(0,blade)
	var mm := MultiMesh.new()
	mm.transform_format=MultiMesh.TRANSFORM_3D
	mm.mesh=mesh
	mm.instance_count=215000
	var rng := RandomNumberGenerator.new()
	rng.seed=193
	for i in mm.instance_count:
		var theta := rng.randf()*TAU
		var r := 56.0*sqrt(rng.randf())*sqrt(rng.randf())
		var root := Vector3(cos(theta)*r,0,sin(theta)*r)
		mm.set_instance_transform(i,Transform3D(Basis(Vector3.UP,rng.randf()*TAU),root))
	return mm

func _ready() -> void:
	view.size=Vector2i(2560,1440)
	view.own_world_3d=true
	view.render_target_update_mode=SubViewport.UPDATE_ALWAYS
	add_child(view)
	view.add_child(camera)
	camera.position=Vector3(0,2,1)
	camera.rotation.x=deg_to_rad(-4)
	var sky := Sky.new()
	sky.process_mode=Sky.PROCESS_MODE_INCREMENTAL
	env.sky=sky
	env.background_mode=Environment.BG_SKY
	camera.environment=env
	var shader := Shader.new()
	shader.code="shader_type sky; void sky(){ COLOR=mix(vec3(.52,.67,.82),vec3(.13,.31,.58),sqrt(max(EYEDIR.y,0.0))); }"
	plain.shader=shader
	cloud.shader=load("res://cloud.gdshader")
	var bytes := FileAccess.get_file_as_bytes("res://weather.rg8")
	if bytes.size()!=256*256*2:
		push_error("Run verify_math.py --write-atlas before launching")
		get_tree().quit(1)
		return
	cloud.set_shader_parameter("weather",ImageTexture.create_from_image(Image.create_from_data(256,256,false,Image.FORMAT_RG8,bytes)))
	meadow.multimesh=make_meadow()
	meadow.cast_shadow=GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	var plane := PlaneMesh.new()
	plane.size=Vector2(320,320)
	receiver.shader=load("res://receiver.gdshader")
	receiver.set_shader_parameter("weather",cloud.get_shader_parameter("weather"))
	ground.mesh=plane
	ground.material_override=receiver
	ground.position.y=-0.005
	view.add_child(ground)
	view.add_child(meadow)
	RenderingServer.viewport_set_measure_render_time(view.get_viewport_rid(),true)
	print("PROBE ",RenderingServer.get_video_adapter_name()," ",view.size)
	switch_mode()

func switch_mode() -> void:
	var mode: String=modes[block]
	camera.rotation.y=0.0
	camera.position.x=0.0
	meadow.visible=mode in ["meadow","combined","coverage"]
	ground.visible=mode in ["floor","weather","temporal"]
	receiver.set_shader_parameter("use_shadow",mode in ["weather","temporal"])
	env.sky.sky_material=cloud if mode in ["cloud","combined","weather"] else plain
	if mode=="temporal":
		var comp:=Compositor.new()
		comp.compositor_effects=[history]
		camera.compositor=comp
	if mode=="coverage":
		if camera.compositor:
			camera.compositor=null
			RenderingServer.call_on_render_thread(history.release)
		env.background_mode=Environment.BG_COLOR
		env.background_color=Color.BLACK
		var count_shader:=Shader.new()
		var original:=blade.shader.code
		count_shader.code=original.left(original.find("void fragment")).replace("cull_disabled, unshaded","cull_disabled, unshaded, blend_add, depth_test_disabled, depth_draw_never")+"void fragment(){ ALBEDO=vec3(0.125); ALPHA=1.0; }"
		blade.shader=count_shader
		var compositor:=Compositor.new()
		compositor.compositor_effects=[coverage]
		camera.compositor=compositor
	frame=0
	times.clear()

func _process(_delta:float) -> void:
	frame+=1
	var secs := frame/90.0
	if modes[block] in ["weather","temporal"]:
		camera.rotation.y=secs*0.12
		camera.position.x=secs*1.2
	cloud.set_shader_parameter("advection_m",Vector2(8,2)*secs)
	receiver.set_shader_parameter("advection_m",Vector2(8,2)*secs)
	blade.set_shader_parameter("time_s",secs if modes[block]!="coverage" else 1.6)
	if modes[block]=="coverage":
		if frame==12:
			coverage.lock.lock()
			coverage.requested=true
			coverage.lock.unlock()
		coverage.lock.lock()
		var counts:PackedInt32Array=coverage.counts
		coverage.lock.unlock()
		if not counts.is_empty():
			print("COVERAGE layers=",counts[0]," pixels=",counts[1]," max=",counts[2]," all=",view.size.x*view.size.y)
			set_process(false)
			get_tree().quit()
		elif frame>240:
			push_error("Coverage readback timed out")
			get_tree().quit(1)
		return
	if frame>WARM:
		times.push_back(RenderingServer.viewport_get_measured_render_time_gpu(view.get_viewport_rid()))
	if frame<WARM+SAMPLES:
		return
	times.sort()
	print("BLOCK ",block," ",modes[block]," median_ms=",times[SAMPLES/2]," p95_ms=",times[ceili(SAMPLES*0.95)-1])
	if modes[block]=="weather" and OS.get_cmdline_user_args().size()>0:
		print("Weather PNG result=",view.get_texture().get_image().save_png(OS.get_cmdline_user_args()[0].get_basename()+"-weather.png"))
	if modes[block]=="temporal" and OS.get_cmdline_user_args().size()>0:
		print("History PNG result=",view.get_texture().get_image().save_png(OS.get_cmdline_user_args()[0].get_basename()+"-history.png"))
	if modes[block]=="combined" and OS.get_cmdline_user_args().size()>0:
		var err := view.get_texture().get_image().save_png(OS.get_cmdline_user_args()[0])
		print("PNG result=",err)
	block+=1
	if block==modes.size():
		set_process(false)
		get_tree().quit()
	else:
		switch_mode()
