extends SceneTree
const Shoreline := preload("res://scripts/LiveShoreline.gd")
const Creatures := preload("res://scripts/CreatureRenderer.gd")
func _initialize() -> void:
	var scene := Shoreline.new()
	scene.camera=Camera3D.new()
	scene.camera.fov=58.0
	scene.heights.resize(64*64)
	scene.living_creatures=Creatures.new()
	var chosen := Creatures.Track.new()
	chosen.pos=Vector3(5,0,5)
	chosen.dims=Vector3(1,2,1)
	chosen.visual={"archetype":2,"density_D":0.2}
	scene.living_creatures.tracks[1]=chosen
	var eye: Vector3=scene._follow_eye(chosen.pos,Vector3.RIGHT,chosen.dims,1.0)
	var look: Vector3=chosen.pos+Vector3.UP
	assert(not scene._creature_occludes(1,eye,look),"target excludes itself")
	var distance: float=Vector2(eye.x-chosen.pos.x,eye.z-chosen.pos.z).length()
	assert(absf(chosen.dims.y/(2*distance*tan(deg_to_rad(29)))-0.4)<0.0001,"envelope occupies 40 percent")
	var other := Creatures.Track.new()
	other.pos=eye.lerp(look,0.5)-Vector3.UP*0.5
	other.dims=Vector3.ONE
	other.yaw=0.7
	other.visual={"archetype":0,"density_D":0.4}
	scene.living_creatures.tracks[2]=other
	assert(scene._creature_occludes(1,eye,look),"rotated other envelope rejects ray")
	other.pos+=Vector3(8,0,0)
	assert(not scene._creature_occludes(1,eye,look),"off-ray creature accepted")
	var pick: Dictionary=scene._capture_pick(2)
	assert(pick.id==1,"capture selects requested archetype")
	print("[CAPTURE] target exclusion=PASS envelope fraction=0.4000 rotated occluder=PASS clear ray=PASS requested archetype=PASS")
	scene.camera.free()
	scene.living_creatures.free()
	scene.free()
	quit()
