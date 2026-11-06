// Sway runs on interpolated sim time: pausing the simulation freezes it.
global uniform float world_time;
// Secondary leaf motion only. Root transform and all SIM condition channels are unchanged.
vec3 ambient_foliage_offset(vec3 point, vec3 root, float strength) {
    float phase = dot(root.xz, vec2(0.71, 0.47));
    float gust = sin(world_time * 1.1 + phase) + sin(world_time * 1.73 + phase * 1.8) * 0.3;
    float bend = clamp(point.y * 2.5, 0.0, 1.0);
    return vec3(gust, 0.0, sin(world_time * 0.9 + phase) * 0.45) * strength * bend;
}
