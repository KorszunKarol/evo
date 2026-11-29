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
	_check_expressed_plan_meshes()
	print("[SDF_RESULT] failures=",failures)
	quit(1 if failures else 0)

func _make_plan_row(seg_count: int, flags: Array, neck: float, tail: float, armour: float, v2_limb: float = 0.0) -> PackedFloat32Array:
	var row := PackedFloat32Array()
	row.resize(80)
	row.fill(0.0)
	row[24] = v2_limb
	var pairs := 0
	for f in flags:
		if int(f) != 0:
			pairs += 1
	row[33] = float(seg_count)
	row[34] = float(pairs)
	row[36] = neck
	row[37] = tail
	row[38] = armour
	row[39] = 0.6
	var leg_sum := 0.0
	for i in seg_count:
		var b := 40 + 5 * i
		row[b] = 0.18 + 0.03 * float(i % 3)
		row[b + 1] = 0.21 + 0.02 * float(i % 2)
		row[b + 2] = 0.34 + 0.02 * float(i % 3)
		row[b + 3] = 0.042
		row[b + 4] = float(flags[i])
		if int(flags[i]) != 0:
			leg_sum += row[b + 2]
	row[35] = 0.9 * (leg_sum / float(pairs)) if pairs > 0 else 0.0
	return row

func _check_expressed_plan_meshes() -> void:
	check(ClassDB.class_exists(&"CreaturePlanMeshBaker"), "CreaturePlanMeshBaker registered")
	if not ClassDB.class_exists(&"CreaturePlanMeshBaker"):
		return
	var baker: Object = ClassDB.instantiate(&"CreaturePlanMeshBaker")
	var cases := [
		["legless_1seg", 1, [0], 0.0, 0.0, 0.0, 0.0, 400, 1200],
		["ref_3seg_4leg", 3, [1, 0, 1], 0.14, 0.22, 0.5, 0.0, 1500, 3200],
		["max_8seg_16leg", 8, [1, 1, 1, 1, 1, 1, 1, 1], 0.14, 0.22, 0.5, 0.0, 4200, 7200],
		["zero_armour_has_no_plates", 3, [1, 0, 1], 0.14, 0.22, 0.0, 0.021, 1500, 2600],
	]
	for spec in cases:
		var label: String = spec[0]
		var row := _make_plan_row(spec[1], spec[2], spec[3], spec[4], spec[5], spec[6])
		var res: Dictionary = baker.call("bake_plan", row, 0)
		check(bool(res.get("ok", false)), "plan bake ok: %s" % label)
		if not bool(res.get("ok", false)):
			continue
		var mesh: ArrayMesh = res["mesh"]
		var arrays: Array = mesh.surface_get_arrays(0)
		var verts: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
		var nrms: PackedVector3Array = arrays[Mesh.ARRAY_NORMAL]
		var idxs: PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
		var pivots: PackedVector3Array = mesh.get_meta("bone_pivots")
		var feet: PackedVector3Array = mesh.get_meta("feet")
		var tris := idxs.size() / 3
		var skin: PackedByteArray = arrays[Mesh.ARRAY_CUSTOM1]
		var plate_vertices := 0
		for i in verts.size():
			if skin[4 * i + 3] == 6:
				plate_vertices += 1
		check((plate_vertices > 0) == (float(spec[5]) > 1e-4), "%s dorsal scutes only with armour (%d plate vertices)" % [label, plate_vertices])
		if plate_vertices > 0:
			_check_scute_contract(label, row, mesh, arrays)
		check(tris >= int(spec[7]) and tris <= int(spec[8]), "%s tris=%d outside [%d, %d]" % [label, tris, int(spec[7]), int(spec[8])])
		check(pivots.size() == 35 and feet.size() == 16, "%s rig array sizes" % label)
		var neck_root: Vector3 = mesh.get_meta("neck_root", Vector3.INF)
		var head_pivot: Vector3 = mesh.get_meta("head_pivot")
		check(neck_root.is_finite() and neck_root.x <= head_pivot.x + 1e-5 and neck_root.y <= head_pivot.y + 1e-5, "%s neck_root sits behind and below the head pivot" % label)
		var min_y := INF
		var bad_v := 0
		for i in verts.size():
			if not verts[i].is_finite() or not nrms[i].is_finite():
				bad_v += 1
			min_y = minf(min_y, verts[i].y)
		check(bad_v == 0, "%s finite vertices/normals" % label)
		check(absf(min_y) < 0.025, "%s feet near y=0 (min_y=%.4f)" % [label, min_y])
		# Check closed manifold edges (every edge incident to exactly 2 triangles).
		var edges := {}
		var deg := 0
		for i in range(0, idxs.size(), 3):
			var a := idxs[i]; var b := idxs[i + 1]; var c := idxs[i + 2]
			if (verts[b] - verts[a]).cross(verts[c] - verts[a]).length_squared() < 1e-18:
				deg += 1
			for e in [[a, b], [b, c], [c, a]]:
				var key := Vector2i(mini(e[0], e[1]), maxi(e[0], e[1]))
				edges[key] = int(edges.get(key, 0)) + 1
		var nonmanifold := 0
		for cnt in edges.values():
			if int(cnt) != 2:
				nonmanifold += 1
		check(deg == 0 and nonmanifold == 0, "%s manifold/nondegenerate (deg=%d nonmanifold=%d)" % [label, deg, nonmanifold])
		if label == "ref_3seg_4leg":
			# Vertical sight-line ray-cast through the snout/jaw opening confirming the analytical cleft stays open.
			var head_p: Vector3 = mesh.get_meta("head_pivot")
			var r_head := 0.35 * row[41]
			var x_cut := head_p.x + 1.79 * r_head
			var z_cut := 0.00011
			var ys: Array[float] = []
			for i in range(0, idxs.size(), 3):
				var p0 := verts[idxs[i]]; var p1 := verts[idxs[i + 1]]; var p2 := verts[idxs[i + 2]]
				var e1 := p1 - p0; var e2 := p2 - p0
				var det := e1.x * e2.z - e2.x * e1.z
				if absf(det) < 1e-12:
					continue
				var dx := x_cut - p0.x; var dz := z_cut - p0.z
				var u := (dx * e2.z - dz * e2.x) / det
				var v := (dz * e1.x - dx * e1.z) / det
				if u >= 0.0 and v >= 0.0 and u + v <= 1.0:
					ys.append(p0.y + u * e1.y + v * e2.y)
			ys.sort()
			var gap_mm := (ys[2] - ys[1]) * 1000.0 if ys.size() >= 4 else 0.0
			check(gap_mm >= 5.0 and gap_mm <= 16.0, "ref_3seg_4leg jaw cleft preserved (gap=%.2f mm, hits=%d)" % [gap_mm, ys.size()])
			print("[PLAN_JAW_CLEFT] gap_mm=%.3f hits=%d" % [gap_mm, ys.size()])
		print("[PLAN_MESH] %s verts=%d tris=%d bytes=%d bake_ms=%.3f min_y=%.4f" % [label, verts.size(), idxs.size() / 3, int(res.buffer_bytes), float(res.bake_ms), min_y])
	# Invalid mismatch between leg_pairs and active flags must reject cleanly (fallback to compatibility).
	var bad_row := _make_plan_row(3, [1, 0, 1], 0.14, 0.22, 0.5, 0.0)
	bad_row[34] = 3.0
	var bad_res: Dictionary = baker.call("bake_plan", bad_row, 0)
	check(not bool(bad_res.get("ok", false)), "mismatched leg_pairs rejected")

	# Live round-trip against EvolutionSimNode.get_visual_truth_snapshot() and CreatureRenderer plan buckets.
	var sim := EvolutionSimNode.new()
	root.add_child(sim)
	sim.reset_sim(0, true)
	sim.set_scenario_name("product_viewer")
	sim.set_telemetry_profile("off")
	var motion: Dictionary = sim.get_creature_motion_state()
	var truth: Dictionary = sim.get_visual_truth_snapshot()
	var ids: PackedInt64Array = motion.ids
	var gids: PackedInt64Array = motion.genome_ids
	var rows: PackedFloat32Array = motion.state
	var stride := int(motion.stride)
	check(stride == 88, "live stride == 88")
	var behaviour_ok := true
	for i in ids.size():
		var b := i * stride
		for k in 3:
			behaviour_ok = behaviour_ok and rows[b + 80 + k] >= 0.0 and rows[b + 80 + k] <= 1.0
		behaviour_ok = behaviour_ok and absf(rows[b + 83]) <= 3.5
	check(behaviour_ok, "behaviour offsets 80..82 in [0, 1] and yaw rate within 3.5 rad/s")
	check(gids.size() == ids.size() and ids.size() == truth.creatures.size() and ids.size() > 0, "live motion & truth counts match")
	var matched_plans := 0
	for i in mini(ids.size(), 12):
		var c: Dictionary = truth.creatures[i]
		var base := i * stride
		check(ids[i] == int(c.id), "round-trip stable id %d" % i)
		check(gids[i] == int(c.genome_id), "round-trip genome_id %d" % i)
		check(int(roundf(rows[base + 33])) == int(c.segment_count), "round-trip segment_count %d" % i)
		check(int(roundf(rows[base + 34])) == int(c.leg_pairs), "round-trip leg_pairs %d" % i)
		check(absf(rows[base + 35] - float(c.hip_height)) < 1e-5, "round-trip hip_height %d" % i)
		check(absf(rows[base + 36] - float(c.neck_length)) < 1e-5, "round-trip neck_length %d" % i)
		check(absf(rows[base + 37] - float(c.tail_length)) < 1e-5, "round-trip tail_length %d" % i)
		check(absf(rows[base + 38] - float(c.armour)) < 1e-5, "round-trip armour %d" % i)
		check(absf(rows[base + 39] - float(c.mouth)) < 1e-5, "round-trip mouth %d" % i)
		var segs: Array = c.segments
		for s in 8:
			var sb := base + 40 + 5 * s
			if s < int(c.segment_count) and s < segs.size():
				var seg: Dictionary = segs[s]
				check(absf(rows[sb] - float(seg.length)) < 1e-5, "round-trip seg length %d.%d" % [i, s])
				check(absf(rows[sb + 1] - float(seg.girth)) < 1e-5, "round-trip seg girth %d.%d" % [i, s])
				check(int(roundf(rows[sb + 4])) == (1 if bool(seg.legs) else 0), "round-trip seg legs %d.%d" % [i, s])
			else:
				check(rows[sb] == 0.0 and rows[sb + 1] == 0.0 and rows[sb + 2] == 0.0 and rows[sb + 3] == 0.0 and rows[sb + 4] == 0.0, "zero-padded unused seg %d.%d" % [i, s])
		matched_plans += 1
	var renderer: Node3D = load("res://scripts/CreatureRenderer.gd").new()
	var gi: Object = load("res://scripts/look/CanopyGiDirector.gd").new()
	renderer.canopy_gi = gi
	renderer.setup()
	root.add_child(renderer)
	renderer.apply_motion_state(motion)
	var plan_bucket_count: int = renderer._plan_buckets.size()
	var plan_visible := 0
	for b_idx in range(6, renderer.buckets.size()):
		plan_visible += renderer.buckets[b_idx].instance.multimesh.visible_instance_count
	check(plan_bucket_count > 0 and plan_visible == ids.size(), "live creatures routed to plan buckets (%d buckets, %d/%d visible)" % [plan_bucket_count, plan_visible, ids.size()])
	check(gi._materials.size() == plan_bucket_count, "CanopyGiDirector registered all plan materials (%d/%d)" % [gi._materials.size(), plan_bucket_count])
	var first_plan: Variant = renderer.buckets[renderer.slots[ids[0]].x] if renderer.slots.has(ids[0]) else null
	if first_plan != null and first_plan.is_plan:
		var t: int = renderer.slots[ids[0]].y * 16
		check(first_plan.trait_texels == 4, "plan buckets carry four trait texels")
		check(is_equal_approx(first_plan.traits[t + 15], rows[83]), "behaviour texel carries the yaw rate")
	_check_plan_bucket_eviction(renderer, gi, motion)
	# Verify world reset clears plan buckets and unregisters CanopyGI materials.
	var empty_reset := {"snapshot_seq": 0, "sim_time": 0.0, "stride": 88, "ids": PackedInt64Array(), "genome_ids": PackedInt64Array(), "state": PackedFloat32Array()}
	renderer.apply_motion_state(empty_reset)
	check(renderer._plan_buckets.size() == 0 and gi._materials.size() == 0 and renderer._resident_plan_bytes == 0, "reset clears plan cache and unregisters GI materials")
	print("[PLAN_ROUNDTRIP] matched=%d live_plan_buckets=%d live_visible=%d/%d reset_cleanup=PASS" % [matched_plans, plan_bucket_count, plan_visible, ids.size()])
	renderer.free()
	sim.free()

## creature_plan.gdshader scales each scute vertex radially (about the trunk axis) off the trunk
## skin point in its CUSTOM0 by shell_sleeve x dilated local radius / ref_len. That is exact only if
## every scute vertex lies on the radial ray through its anchor, and each plate's crest stands
## exactly ref_len above a midline anchor one segment radius off the axis.
func _check_scute_contract(label: String, row: PackedFloat32Array, mesh: ArrayMesh, arrays: Array) -> void:
	var verts: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	var skin: PackedByteArray = arrays[Mesh.ARRAY_CUSTOM1]
	var c0 := floats(arrays[Mesh.ARRAY_CUSTOM0])
	var c2 := floats(arrays[Mesh.ARRAY_CUSTOM2])
	var axis_y: float = (mesh.get_meta("bone_pivots") as PackedVector3Array)[0].y
	var seg_count := int(row[33])
	var off_ray := 0
	var above_crest := 0
	var crests := 0
	for i in verts.size():
		if skin[4 * i + 3] != 6:
			continue
		var anchor := Vector3(c0[3 * i], c0[3 * i + 1], c0[3 * i + 2])
		var radial := Vector3(0.0, anchor.y - axis_y, anchor.z).normalized()
		var rel := verts[i] - anchor
		var t := rel.dot(radial)
		if (rel - radial * t).length() > 1e-5:
			off_ray += 1
		if t > c2[2 * i] + 1e-5:
			above_crest += 1
		if absf(anchor.z) < 1e-6 and absf(t - c2[2 * i]) < 1e-5:
			for s in seg_count:
				if absf(anchor.y - axis_y - 0.5 * row[41 + 5 * s]) < 1e-5:
					crests += 1
					break
	check(off_ray == 0 and above_crest == 0, "%s scute vertices on their radial anchor rays (off=%d above_crest=%d)" % [label, off_ray, above_crest])
	check(crests >= seg_count, "%s one exact midline crest per scute (%d/%d)" % [label, crests, seg_count])
	print("[PLAN_SCUTE] %s off_ray=%d above_crest=%d midline_crests=%d/%d" % [label, off_ray, above_crest, crests, seg_count])

## Genomes that leave the snapshot keep their bucket hidden for the grace period, then release it
## (material unregistered, GPU instance storage freed, pool tail trimmed); a returning genome rebakes.
func _check_plan_bucket_eviction(renderer: Node3D, gi: Object, motion: Dictionary) -> void:
	var ids: PackedInt64Array = motion.ids
	var gids: PackedInt64Array = motion.genome_ids
	var rows: PackedFloat32Array = motion.state
	var stride := int(motion.stride)
	var constants: Dictionary = renderer.get_script().get_script_constant_map()
	var grace: int = constants["PLAN_BUCKET_GRACE_SNAPSHOTS"]
	var first: int = constants["FIRST_PLAN_BUCKET"]
	var full_buckets: int = renderer._plan_buckets.size()
	var survivor := {"snapshot_seq": int(motion.snapshot_seq), "sim_time": float(motion.sim_time), "stride": stride,
		"ids": PackedInt64Array([ids[0]]), "genome_ids": PackedInt64Array([gids[0]]), "state": rows.slice(0, stride)}
	for k in grace:
		survivor.snapshot_seq += 1
		survivor.sim_time += 0.1
		renderer.apply_motion_state(survivor)
		if k == grace - 2:
			var hidden := 0
			for idx in range(first, renderer.buckets.size()):
				var b: Variant = renderer.buckets[idx]
				if b.active_plan and b.count == 0 and not b.instance.visible and b.instance.multimesh.visible_instance_count == 0:
					hidden += 1
			check(renderer._plan_buckets.size() == full_buckets and hidden == full_buckets - 1,
				"extinct plan buckets kept hidden during grace (%d/%d hidden)" % [hidden, full_buckets - 1])
	var active := 0
	var resident := 0
	var released := 0
	for idx in range(first, renderer.buckets.size()):
		var b: Variant = renderer.buckets[idx]
		if b.active_plan:
			active += 1
			resident += b.buffer_bytes
		elif b.instance.multimesh.instance_count == 0 and b.material == null and renderer._free_plan_slots.has(idx):
			released += 1
	var tail_active: bool = renderer.buckets.size() == first or renderer.buckets[-1].active_plan
	check(renderer._plan_buckets.size() == 1 and active == 1 and gi._materials.size() == 1 and renderer._resident_plan_bytes == resident,
		"extinct plan buckets evicted after %d snapshots (%d left, %d GI materials)" % [grace, renderer._plan_buckets.size(), gi._materials.size()])
	check(tail_active and released == renderer.buckets.size() - first - active, "evicted buckets release GPU storage and the pool tail is trimmed")
	renderer.apply_motion_state(motion.merged({"snapshot_seq": survivor.snapshot_seq + 1, "sim_time": survivor.sim_time + 0.1}, true))
	var plan_visible := 0
	for idx in range(first, renderer.buckets.size()):
		plan_visible += renderer.buckets[idx].instance.multimesh.visible_instance_count
	check(renderer._plan_buckets.size() == full_buckets and plan_visible == ids.size(), "returning genomes rebake into plan buckets")
	print("[PLAN_EVICTION] grace=%d buckets %d -> %d -> %d pool=%d released=%d" % [grace, full_buckets, active, renderer._plan_buckets.size(), renderer.buckets.size() - first, released])
