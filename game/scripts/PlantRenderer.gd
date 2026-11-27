class_name PlantRenderer
extends Node3D

var flora := FloraDioramaRenderer.new()

func setup() -> void:
	name = "LivingVegetation"
	flora.setup()
	add_child(flora)
