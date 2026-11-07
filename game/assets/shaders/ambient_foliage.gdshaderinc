#include "res://assets/shaders/look_wind.gdshaderinc"
// Sway runs on interpolated sim time: pausing the simulation freezes it.
// Secondary leaf motion only. Root transform and all SIM condition channels are unchanged.
// The shared wind field (look_wind) bends the plant; `strength` scales it per species.
vec3 ambient_foliage_offset(vec3 point, vec3 root, float strength) {
    float bend = clamp(point.y * 2.5, 0.0, 1.0);
    vec2 w = wind_bend(root.xz, bend, 1.0, fract(dot(root.xz, vec2(0.71, 0.47)))) * strength * 12.0;
    return vec3(w.x, 0.0, w.y);
}
