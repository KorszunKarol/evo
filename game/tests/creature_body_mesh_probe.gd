extends SceneTree
const Body := preload("res://scripts/CreatureBodyMesh.gd")
var failures := 0
func check(ok: bool, message: String) -> void:
	if not ok:
		failures += 1
		push_error(message)
func floats(data: Variant) -> PackedFloat32Array:
	return data.to_float32_array() if data is PackedByteArray else data
func _initialize() -> void:
	for a in 6:
		var result: Dictionary = CreatureSdfBaker.new().bake(a,Body.RESOLUTIONS[a])
		var mesh: ArrayMesh = result.mesh
		var arrays: Array = mesh.surface_get_arrays(0)
		var vertices: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
		var indices: PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
		var uv2: PackedVector2Array = arrays[Mesh.ARRAY_TEX_UV2]
		var c0 := floats(arrays[Mesh.ARRAY_CUSTOM0])
		var c1 := floats(arrays[Mesh.ARRAY_CUSTOM1])
		var c2 := floats(arrays[Mesh.ARRAY_CUSTOM2])
		var highs := PackedVector3Array()
		var edges := {}
		var degenerate := 0
		var bounds_errors := 0
		var weight_errors := 0
		var parents := PackedInt32Array()
		parents.resize(vertices.size())
		for i in vertices.size():
			parents[i]=i
			var w: float = c0[i*4+2]
			if not is_finite(w) or w<0.0 or w>1.0 or absf((w+(1.0-w))-1.0)>0.000001:
				weight_errors+=1
			check(c0[i*4]>=0 and c0[i*4]<=18 and c0[i*4+1]>=0 and c0[i*4+1]<=18,"bone index")
			check((arrays[Mesh.ARRAY_NORMAL] as PackedVector3Array)[i].is_finite(),"finite normal")
			check((arrays[Mesh.ARRAY_COLOR] as PackedColorArray)[i]==Color.WHITE,"white vertex colour")
			var high := vertices[i]
			if int(uv2[i].x)!=2:
				high+=Vector3(c1[i*4],c1[i*4+1],c1[i*4+2])+Vector3(c2[i*4],c2[i*4+1],c2[i*4+2])
			highs.append(high)
			for p in [vertices[i],high]:
				if not p.is_finite() or absf(p.x)>0.5001 or p.y< -0.0001 or p.y>1.0001 or absf(p.z)>0.5001:
					bounds_errors+=1
		for i in range(0,indices.size(),3):
			var tri := [indices[i],indices[i+1],indices[i+2]]
			if (highs[tri[1]]-highs[tri[0]]).cross(highs[tri[2]]-highs[tri[0]]).length_squared()<1e-18:
				degenerate+=1
			for e in 3:
				var x: int=tri[e]
				var y: int=tri[(e+1)%3]
				var key := Vector2i(mini(x,y),maxi(x,y))
				var count: Vector2i=edges.get(key,Vector2i.ZERO)
				edges[key]=count+Vector2i(1,1 if x<y else -1)
				var rx:=x
				var ry:=y
				while parents[rx]!=rx: rx=parents[rx]
				while parents[ry]!=ry: ry=parents[ry]
				parents[rx]=ry
		var open_edges := 0
		for count: Vector2i in edges.values():
			if count.x!=2 or count.y!=0: open_edges+=1
		var skin_components := {}
		for i in int(mesh.get_meta("skin_vertices")):
			var root:=i
			while parents[root]!=root: root=parents[root]
			if not skin_components.has(root): skin_components[root]=[0,Vector3.ZERO]
			skin_components[root][0]+=1
			skin_components[root][1]+=highs[i]
		check(result.triangles>=3000 and result.triangles<=8000,"triangle range %d"%a)
		check(open_edges==0,"watertight %d: %d"%[a,open_edges])
		check(degenerate==0,"degenerate triangles %d"%a)
		check(bounds_errors==0,"envelope %d: %d"%[a,bounds_errors])
		check(weight_errors==0,"skin weights %d"%a)
		check(skin_components.size()==1,"continuous skin %d components=%d"%[a,skin_components.size()])
		print("[SDF_MESH] archetype=%d triangles=%d vertices=%d bake_ms=%.3f open_edges=%d degenerate=%d bounds_errors=%d weight_errors=%d skin_components=%d"%[a,result.triangles,result.vertices,result.bake_ms,open_edges,degenerate,bounds_errors,weight_errors,skin_components.size()])
	print("[SDF_RESULT] failures=",failures)
	quit(1 if failures else 0)
