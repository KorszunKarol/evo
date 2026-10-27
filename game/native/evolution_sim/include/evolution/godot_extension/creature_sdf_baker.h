#pragma once
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>

namespace evolution::godot_extension {
class CreatureSdfBaker : public godot::RefCounted {
  GDCLASS(CreatureSdfBaker, godot::RefCounted)
public:
  godot::Dictionary bake(int archetype, int resolution = 40) const;

protected:
  static void _bind_methods();
};
} // namespace evolution::godot_extension
