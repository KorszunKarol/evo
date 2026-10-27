extends SceneTree
const Morphology := preload("res://scripts/CreatureMorphology.gd")
func _initialize() -> void:
	var maximum_delta := 0.0
	var maximum_s := 0.0
	var maximum_v := 0.0
	var comparisons := 0
	for axis in 3:
		for a in [0.0, 0.02, 0.08, 0.5, 1.0]:
			for b in [0.0, 0.02, 0.08, 0.5, 1.0]:
				var previous := Color.BLACK
				for i in 4097:
					var channels := [a,b]
					channels.insert(axis, float(i) / 4096.0)
					var c := Morphology.pigment_for(Color(channels[0], channels[1], channels[2]))
					maximum_s = maxf(maximum_s, c.s)
					maximum_v = maxf(maximum_v, c.v)
					if i > 0:
						maximum_delta = maxf(maximum_delta, maxf(absf(c.r - previous.r), maxf(absf(c.g - previous.g), absf(c.b - previous.b))))
						comparisons += 1
					previous = c
	for i in 4097:
		var grey := float(i) / 4096.0
		var c := Morphology.pigment_for(Color(grey, grey, grey))
		assert(c.r == c.g and c.g == c.b, "achromatic pigment")
	assert(maximum_delta < 0.004, "RGB continuity bound at step 1/4096")
	assert(maximum_s <= 0.450001 and maximum_v <= 0.600001, "pigment range")
	print("[PIGMENT] comparisons=%d step=0.000244140625 max_channel_delta=%.9f max_S=%.9f max_V=%.9f achromatic=4097/4097" % [comparisons, maximum_delta, maximum_s, maximum_v])
	quit()
