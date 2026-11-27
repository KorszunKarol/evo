extends Node3D

# The distant water is a separate presentation surface. The simulated water mesh
# is 15 mm higher and retains its shoreline, depth and interaction material.
const WATER_NORMAL := preload("res://assets/look/water_normal.png")
const OCEAN_SHADER := """
shader_type spatial;
render_mode unshaded, fog_disabled, cull_disabled;
#include "res://assets/shaders/diorama_clouds.gdshaderinc"

global uniform vec3 look_sky_horizon;
global uniform vec3 look_sky_zenith;
global uniform vec3 look_sun_color;
global uniform float world_time;
global uniform float daylight;
global uniform float look_mask_pass;
uniform sampler2D water_normal : hint_normal, filter_linear_mipmap, repeat_enable;
uniform vec2 island_extent;
varying vec3 sea_pos;

vec3 linear_sky(vec3 c) {
	return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

void vertex() {
	sea_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
	vec2 q = sea_pos.xz;
#ifdef COAST_BLEND
	float inset = min(min(q.x, q.y), min(island_extent.x - q.x, island_extent.y - q.y));
	if (inset > 12.0) { discard; }
	ALPHA = 1.0 - smoothstep(0.0, 12.0, inset);
#else
	// Leave the live island interior open so diorama_pond refracts the real
	// submerged terrain bed instead of hitting this plane 15 mm underneath it.
	if (q.x > 0.0 && q.y > 0.0 && q.x < island_extent.x && q.y < island_extent.y) {
		discard;
	}
#endif
	vec3 ray = CAMERA_POSITION_WORLD - sea_pos;
	float distance_m = length(ray);
	vec3 view_dir = ray / max(distance_m, 0.001);
	float t = world_time;
	// Rotate the second octave to break up the dominant wave direction.
	vec2 chop = texture(water_normal, q * 0.037 + t * vec2(0.012, 0.007)).rg - 0.5;
	vec2 swell_uv = mat2(vec2(0.8, 0.6), vec2(-0.6, 0.8)) * q;
	vec2 swell = texture(water_normal, swell_uv * 0.014 - t * vec2(0.004, 0.009)).rg - 0.5;
	vec2 wave = (swell * 0.24 + chop * 0.13) * (1.0 - smoothstep(100.0, 440.0, distance_m));
	vec3 n = normalize(vec3(wave.x, 1.0, wave.y));
	vec3 reflected = reflect(-view_dir, n);
	vec3 horizon = linear_sky(look_sky_horizon);
	vec3 sky = mix(horizon, linear_sky(look_sky_zenith), sqrt(max(reflected.y, 0.0)));
	float fresnel = 0.024 + 0.976 * pow(1.0 - clamp(dot(n, view_dir), 0.0, 1.0), 5.0);
	float transmission = cloud_shadow(sea_pos);
	float glint = pow(max(dot(reflected, sun_direction), 0.0), 85.0) * smoothstep(0.0, 0.12, sun_direction.y);
	vec3 deep = vec3(0.034, 0.128, 0.155) * mix(0.27, 0.9, daylight) * mix(0.72, 1.0, transmission);
	vec3 water = mix(deep, sky, fresnel) + look_sun_color * glint * transmission * 0.46;
	vec2 outside = max(max(-q, q - island_extent), vec2(0.0));
	float offshore = smoothstep(0.0, 28.0, length(outside));
	water = mix(water * vec3(0.77, 0.64, 0.73), water, offshore);
	float haze = smoothstep(120.0, 820.0, distance_m);
	ALBEDO = mix(water, horizon, haze) * (1.0 - look_mask_pass);
}
"""

const RIDGE_SHADER := """
shader_type spatial;
render_mode unshaded, fog_disabled, cull_disabled;

global uniform vec3 look_sky_horizon;
global uniform float look_mask_pass;
global uniform vec3 sun_direction;
varying vec3 ridge_pos;

void vertex() {
	ridge_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
	vec3 c = look_sky_horizon;
	vec3 horizon = mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
	vec3 normal = normalize(cross(dFdx(ridge_pos), dFdy(ridge_pos)));
	float light = 0.5 + 0.5 * dot(normal, sun_direction);
	vec3 rock = horizon * mix(vec3(0.38, 0.52, 0.60), vec3(0.56, 0.67, 0.69), light);
	float distance_m = distance(CAMERA_POSITION_WORLD, ridge_pos);
	float air = exp(-distance_m * 0.0017);
	ALBEDO = mix(horizon, rock, air * COLOR.r) * (1.0 - look_mask_pass);
}
"""

func build(terrain: WorldRenderer) -> void:
	name = "HorizonSkirt"
	var extent := Vector2(terrain.terrainWidth - 1, terrain.terrainHeight - 1) * terrain.terrainCell
	var center := extent * 0.5
	position = Vector3(center.x, terrain.surfaceLevel, center.y)
	_build_coast(terrain, extent)
	var ocean := PlaneMesh.new()
	ocean.size = Vector2(2000.0, 2000.0)
	var sea := _add_surface(ocean, OCEAN_SHADER, "Ocean")
	sea.set_shader_parameter("water_normal", WATER_NORMAL)
	sea.set_shader_parameter("island_extent", extent)

	# Feather the outer water over the last metres of the live pond. This keeps
	# the pond material and depth/ripple maps active across the rest of the grid.
	var coast_blend := PlaneMesh.new()
	coast_blend.size = extent
	coast_blend.center_offset.y = 0.024
	var blend := _add_surface(coast_blend, "#define COAST_BLEND\n" + OCEAN_SHADER, "CoastalWater")
	blend.render_priority = 2
	blend.set_shader_parameter("water_normal", WATER_NORMAL)
	blend.set_shader_parameter("island_extent", extent)

	var vertices := PackedVector3Array()
	var colors := PackedColorArray()
	var indices := PackedInt32Array()
	const SECTIONS := 512
	for ring in 3:
		var radius := 465.0 + 300.0 * float(ring)
		var start := vertices.size()
		for i in SECTIONS + 1:
			var angle := TAU * float(i) / float(SECTIONS)
			var azimuth := Vector2(cos(angle), sin(angle))
			var phase := angle + 0.74 * float(ring)
			# Six-octave ridged multifractal mountain silhouette (alpine peaks, not smooth sine bumps).
			var r0 := 1.0 - absf(sin(phase * 3.0 + 0.4 * float(ring)))
			var r1 := 1.0 - absf(sin(phase * 7.0 + 1.8))
			var r2 := 1.0 - absf(sin(phase * 15.0 - 0.9 + 0.5 * float(ring)))
			var r3 := 1.0 - absf(sin(phase * 31.0 + 2.3))
			var r4 := 1.0 - absf(sin(phase * 59.0 - 1.4))
			var r5 := 1.0 - absf(sin(phase * 97.0 + 0.7))
			var envelope := clampf(0.45 + 0.55 * sin(phase * 2.0 + 1.1 * float(ring)), 0.12, 1.0)
			var profile := (r0 * r0 * 0.46 + r1 * r1 * 0.27 + r2 * r2 * 0.15 + r3 * r3 * 0.075 + r4 * 0.03 + r5 * 0.015) * envelope
			var crest := maxf(0.0, profile - 0.09) * (76.0 + 38.0 * float(ring))
			var base_radius := radius - 34.0 - 16.0 * sin(phase * 7.0 + 1.2)
			var shoulder := radius - 18.0 - 8.0 * sin(phase * 13.0)
			var shoulder_h := crest * (0.42 + 0.14 * r2)
			vertices.append(Vector3(azimuth.x * base_radius, -0.3, azimuth.y * base_radius))
			vertices.append(Vector3(azimuth.x * shoulder, shoulder_h, azimuth.y * shoulder))
			vertices.append(Vector3(azimuth.x * radius, crest, azimuth.y * radius))
			colors.append(Color(0.04, 0.0, 0.0))
			colors.append(Color(0.65, 0.0, 0.0))
			colors.append(Color(1.0, 0.0, 0.0))
			if i < SECTIONS:
				var j := start + i * 3
				indices.append_array(PackedInt32Array([j, j + 1, j + 3, j + 3, j + 1, j + 4,
					j + 1, j + 2, j + 4, j + 4, j + 2, j + 5]))
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_COLOR] = colors
	arrays[Mesh.ARRAY_INDEX] = indices
	var ridges := ArrayMesh.new()
	ridges.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	_add_surface(ridges, RIDGE_SHADER, "DistantRidges")

# Continue the live mesh's boundary vertices into a shallow shelf with a
# varying shoreline. The presentation shelf sits outside the simulated grid.
func _build_coast(terrain: WorldRenderer, extent: Vector2) -> void:
	var width := terrain.terrainWidth
	var depth := terrain.terrainHeight
	var boundary := PackedInt32Array()
	for x in range(width - 1):
		boundary.append(x)
	for z in range(depth - 1):
		boundary.append(z * width + width - 1)
	for x in range(width - 1, 0, -1):
		boundary.append((depth - 1) * width + x)
	for z in range(depth - 1, 0, -1):
		boundary.append(z * width)

	var terrain_arrays := terrain.terrain_instance.mesh.surface_get_arrays(0)
	var source_vertices: PackedVector3Array = terrain_arrays[Mesh.ARRAY_VERTEX]
	var source_normals: PackedVector3Array = terrain_arrays[Mesh.ARRAY_NORMAL]
	var source_colors: PackedColorArray = terrain_arrays[Mesh.ARRAY_COLOR]
	var vertices := PackedVector3Array()
	var colors := PackedColorArray()
	var indices := PackedInt32Array()
	const RINGS: Array[float] = [0.0, 0.22, 0.48, 0.76, 1.0]
	var ring_count := RINGS.size()
	for i in boundary.size():
		var index := boundary[i]
		var edge := source_vertices[index]
		var xz := Vector2(edge.x, edge.z)
		var from_low := Vector2.ONE - (xz / 7.0).clamp(Vector2.ZERO, Vector2.ONE)
		var from_high := Vector2.ONE - ((extent - xz) / 7.0).clamp(Vector2.ZERO, Vector2.ONE)
		var outward := (from_high - from_low).normalized()
		var taper := 4.5 + 2.8 * sin(xz.dot(Vector2(0.18, 0.15))) + 1.6 * sin(xz.dot(Vector2(0.41, -0.58))) + 0.7 * sin(xz.dot(Vector2(0.92, 0.83)))
		var rise := maxf(0.0, edge.y - terrain.surfaceLevel)
		# Keep high coastal bluffs steeper so triplanar cliff PBR reads naturally instead of a long ramp.
		var reach := maxf(2.4, taper + 1.05 * rise)
		for r_idx in ring_count:
			var t := RINGS[r_idx]
			var crag := sin(xz.dot(Vector2(0.67, 0.51)) + t * 5.0) * 0.42 * sin(t * PI)
			var shelf_xz := xz + outward * (reach * t + crag)
			var s := t * t * (3.0 - 2.0 * t)
			var shelf_height: float = lerpf(edge.y, terrain.surfaceLevel - 0.85, s)
			if r_idx > 0 and r_idx < ring_count - 1:
				shelf_height += 0.28 * sin(xz.dot(Vector2(0.53, -0.47)) + t * 4.2) * sin(t * PI)
			vertices.append(Vector3(shelf_xz.x, shelf_height, shelf_xz.y) - position)
			colors.append(source_colors[index])
		for row in ring_count - 1:
			var a := i * ring_count + row
			var b := ((i + 1) % boundary.size()) * ring_count + row
			indices.append_array(PackedInt32Array([a, a + 1, b, b, a + 1, b + 1]))

	var normals := PackedVector3Array()
	var tangents := PackedFloat32Array()
	for i in boundary.size():
		var before := ((i + boundary.size() - 1) % boundary.size()) * ring_count
		var after := ((i + 1) % boundary.size()) * ring_count
		for row in ring_count:
			var along := vertices[after + row] - vertices[before + row]
			var across := vertices[i * ring_count + mini(row + 1, ring_count - 1)] - vertices[i * ring_count + maxi(row - 1, 0)]
			var normal := source_normals[boundary[i]] if row == 0 else along.cross(across).normalized()
			var tangent := (Vector3.RIGHT - normal * normal.x).normalized()
			normals.append(normal)
			tangents.append_array(PackedFloat32Array([tangent.x, tangent.y, tangent.z, -1.0]))

	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_COLOR] = colors
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_TANGENT] = tangents
	arrays[Mesh.ARRAY_INDEX] = indices
	var shelf := ArrayMesh.new()
	shelf.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	var shore := MeshInstance3D.new()
	shore.name = "CoastalShelf"
	shore.mesh = shelf
	shore.material_override = terrain.terrain_instance.material_override
	add_child(shore)

func _add_surface(mesh: Mesh, shader_code: String, surface_name: String) -> ShaderMaterial:
	var shader := Shader.new()
	shader.code = shader_code
	var material := ShaderMaterial.new()
	material.shader = shader
	var instance := MeshInstance3D.new()
	instance.name = surface_name
	instance.mesh = mesh
	instance.material_override = material
	instance.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	instance.gi_mode = GeometryInstance3D.GI_MODE_DISABLED
	add_child(instance)
	return material
