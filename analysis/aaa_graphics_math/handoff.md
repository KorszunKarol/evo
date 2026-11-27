# Implementing live biosphere lighting in Godot 4.4.1

## Delivery order

1. **First visual milestone.** Give the terrain, plant materials and creatures the same canopy response. Ship one global sun/cloud coordinate system, a debuggable sky/direct/bounce split, stable dapple and triangle-correct grass roots. Replace sparse cosmetic clumps close to the camera with the persistent root set. Use the existing kit at middle distances. These changes target the largest visible discontinuities, especially beneath a crown, on a busy trail and at ankle height. The “80%” prioritization is qualitative until blind comparisons of these three views.
2. **Weather and continuity.** Plug the runnable quarter-resolution cloud shader and its receiver include into the same clock as flora. Add low-sun shadow-cache quadrature, cloud-aware pond reflections, aerial perspective and history only when motion captures show a benefit. Share the simulation's spatial wind with blades and leaves. Apply capsule wake after steady wind.
3. **Hero close-ups.** Author a modular plant with branch attachments and scan metrics. Evaluate branch frames once per commit/hero, interpolate in the material and budget by actual projected size. Compare zero-wood, four-stem, severe browse and steep-slope cases before replacing existing low-detail species batches.

## One immutable packet per diagnostic flora epoch

Proposed addition at the `sim_api` snapshot boundary, requested with `include_landscape`; keep it optional for older and non-V3 renderers. A viewer-side presentation worker reads this packet. The ecological ledger, tick loop, simulation randomness and digest must be independent of render quality and camera position.

| Field | Representation and producer |
|---|---|
| Identity | uint64 world_generation, uint64 commit_tick, uint32 cadence_ticks, uint32 width/depth, float32 cell_m, world-space XZ origin in metres. Increment generation on reset/load. Include schema version. |
| Receiver optics | For each (band, z, x) emit L≥0, L-weighted reflected RGB and L-weighted transmitted RGB; 7 float32 channels per sample for a straightforward reference packet. Normalization by L occurs at use. Empty bands have zero moments. Stock V3's colours are affine in x=(LMA−40)/200, so two float32 moments (L,ΣLx) reproduce all six channels exactly before rounding. Use that 1,433,600 B compact packet on the current schema. Keep wood/soil optics in a separate optional projection. |
| Herb optical area | One float32 sum of L restricted to stem_count=0 per receiver, plus area-weighted broad-leaf/dissection moments if rendering distinct leaf shapes. This groundcover aggregate is derived from the complete diagnostic receiver set. Capped per-plant snapshot lists are insufficient. |
| Landscape | The existing humus/litter, soil_moisture, compaction_trail, canopy_shade and soil_linear_rgb at the same epoch. Litter has stock units, so map it to a visible fraction, e.g. h/(h+h₅₀) with h₅₀ measured from the captured stock distribution. |
| Terrain | Retain immutable vertex heights in metres, dimensions, cell size, grid origin, water mask/level and the mesh's +X-to-+Z cell diagonal. Use terrain and flora extents independently. |
| Air | Mode = ambient viewer / regional OU / intermittent faces; time of committed air update; cell size, width, depth; signed m/s. For intermittent use ux_by_z[air_depth], uz_by_x[air_width] or the equivalent two-mode parameters plus grid size and completed sample time. |
| Dynamic instances | Stable plant ID/anchor and existing schema-3 trait rows; per-agent body radius, previous/current position and snapshot time for wake capsules. Evict history by generation and sim time. |

Immediately after the diagnostic CSR is complete, accumulate `a=edge.credit[b]/cell_unit` into band `min(b,shapes[seat].top_band)`; add `a*x` for the coloured moment. Publish after morphology for that epoch is valid. The growth illumination pass overwrites credits with photon shares. Pin the committed epoch while a presentation worker copies it, and include a generation/tick token on asynchronous work. Bites during the interval update plant geometry but do not mutate an already-issued optical packet. With dimension changes allocate new resources and initialize both history pages to the first valid commit. With normal playback bind complete previous/current pairs together, using the existing presentation interpolation time. With skipped epochs blend from the displayed state or explicitly reset on a camera/time cut. Upload subregions only when changed; a full snapshot of 1,433,600 B plus 102,400 B of herb area at 2 Hz is 3.072 MB/s before existing landscape data.

## Canopy textures and materials

Two GPU pages each own an R8 array of seven optical depths, RG32_UINT array of eight interface fluxes, RG8 array of eight directional gap/ambient visibilities, h_max, the interface metres, max sun flux and max sky flux. Use (width,depth) for XZ. For odd dimensions the coarse size is ceil(fine/2) and the last footprint is clipped. Linear colour throughout. The direct component is mean *canopy* transmission, with solid terrain occlusion applied once via the geometric sun/terrain visibility. For AO the visibility channel includes the terrain horizon. A hillside hit can return a separate zero terrain gate when combining a ray with shadow cascades; emit zero from the coarse direct cache on blocked paths outside cascades. Use volume or arrays with mip level zero. Existing sampler and terrain caches can be reused.

In RG32_UINT, word 0 = sun basis, word 1 = sky basis. The low 16 bits of each word encode D, high 16 encode U. RGB565 bits [15:11],[10:5],[4:0] store round(sqrt(flux/scale) × (31,63,31)). Store sky D after removing its uncollided component. For Forward+, use `RenderingDevice.DATA_FORMAT_R32G32_UINT` with a `Texture2DArrayRD` wrapper, or do integer fetch in an RD lighting pass and expose a resolved float texture. Probe device format sampling support on startup. CPU bytes are little endian on this target. Set unused optical scale to one for an empty page. Pack R8 as round(255h/h_max). For leaf-only μ=1, optical quantization bounds direct transmittance by an optical-depth error ≤7h_max/510; expose that numerical error in a debug view for dense canopies.

```glsl
// Godot spatial shader helpers. One call at an interface, one basis.
// rg32ui nearest fetch first; horizontal filtering happens after decoding.
vec3 decode565(uint word, float scale) {
    vec3 q = vec3(float((word >> 11u) & 31u), float((word >> 5u) & 63u),
                  float(word & 31u)) / vec3(31.0, 63.0, 31.0);
    return q*q*scale;
}
vec3 interface_flux(usampler2DArray lut, ivec3 cell_band,
                    bool sky_basis, bool up, float scale) {
    uvec2 basis = texelFetch(lut, cell_band, 0).rg;
    uint pair = sky_basis ? basis.y : basis.x;
    return decode565(up ? pair >> 16u : pair & 65535u, scale);
}
float fleck(float p, float rank_u, float resolved_fraction) {
    float w = min(0.06, min(p, 1.0-p));
    if (w <= 0.0) { return p; }
    float v = 1.0-smoothstep(p-w,p+w,rank_u);
    return mix(p,v,resolved_fraction);
}
vec3 diffuse_environment(vec3 D, vec3 U, vec3 world_normal) {
    return mix(U,D,clamp(0.5+0.5*world_normal.y,0.0,1.0)) / PI;
}
```

Sample coarse coordinates as `(world.xz-origin)/(2*cell_m)-0.5`. Gather four neighboring integer cells, discard donors across a terrain wall, and renormalize the weights. At each bracketing interface compute D=(DskyResidual+Vhemisphere)×Esky + Dsun×Esolar_horizontal×cloud_at_crown; U=Usky×Esky+Usun×Esolar_horizontal×cloud_at_crown. Blend interfaces by smoothstep in **metres**, then epochs in linear flux. For white passive columns, sum incident top, reflected top and integrated absorption as in `verify_math.py`. In Godot write `IRRADIANCE=vec4(diffuse_environment(D,U,n_world),1.0)` in fragment, with engine exposure and calibrated irradiance-to-diffuse units verified using an open horizontal white patch. Godot's Forward+ material stage multiplies this ambient term by the material albedo. Keep specular cubemap response separate. Water uses the same sky/cloud lighting direction with a small diffuse body and its specular reflection.

In the project's directional light function multiply the directional irradiance and specular by a common visibility. A minimal *diffuse-only* example follows. Materials with GGX, foliage backlight or skin need the same factor in their existing direct BRDF. Godot replaces built-in `light()` when a custom implementation is declared. Preserve other lights, attenuation and material BRDF terms in that implementation.

```glsl
// sun_visibility is a material varying or fragment-to-light value, in [0,1].
// With a single sun, multiply unclipped fleck visibility by cloud transmittance.
void light() {
    float visibility = LIGHT_IS_DIRECTIONAL ? sun_visibility : 1.0;
    DIFFUSE_LIGHT += max(dot(NORMAL,LIGHT),0.0) * LIGHT_COLOR * (ATTENUATION*visibility/PI);
}
```

Keep terrain/opaque-wood CSMs active. Partition the foliage casters into resolved and unresolved subsets so the direct multiplier only describes missing coverage. In transitions use stable per-instance assignment or mix full direct visibilities with complementary LOD weights. Replacing the whole ambient material with emission would bypass normal, AO and exposure handling.

## Meadow dispatch and the terrain contact point

Reuse `MultiMeshInstance3D` with 8 m tile bounds on Godot 4.4. Cull tiles on their bounds, then bulk-write a stable rank-major prefix to each mesh family. Retain tile storage and update the circular indices on a camera-cell crossing. Use `INSTANCE_CUSTOM` for local root/rank data only where the shader does not already use these lanes for flora trait pages. A meadow material may instead reconstruct from `INSTANCE_ID` and a per-tile origin. Aim to draw only the interval with nonzero coverage. A compute-driven replacement needs an RD-owned draw pass, compatible buffers, explicit barriers from compute writes to indirect/vertex reads, correct depth and shadow participation; Godot 4.4 scene materials do not consume arbitrary RD-generated indirect arguments by assigning a MultiMesh property.

```glsl
float ribbon_coverage(float r2, float ecology, float rank) {
    float p = 1.0;
    p -= 0.55*smoothstep(144.0,576.0,r2);
    p -= 0.32*smoothstep(576.0,1600.0,r2);
    p -= 0.13*smoothstep(1600.0,3136.0,r2);
    return clamp(80.0*ecology*max(p,0.0)-rank,0.0,1.0);
}
float triangle_height(vec2 f, vec4 h) { // h = 00,10,01,11
    if (f.x+f.y <= 1.0) { return h.x + f.x*(h.y-h.x) + f.y*(h.z-h.x); }
    return h.w + (1.0-f.x)*(h.z-h.w) + (1.0-f.y)*(h.y-h.w);
}
vec3 bent_centre(vec3 root, vec3 n, vec3 bend_dir, float angle, float t, float len) {
    float a=t*angle;
    if (abs(a)<0.001) {
        return root+len*t*(n*(1.0-a*a/6.0)+bend_dir*(a*0.5));
    }
    return root+len/angle*(n*sin(a)+bend_dir*(1.0-cos(a)));
}
```

For a candidate root sample E at its world XZ. A site rank is immutable across ring transitions. Multiply ribbon width by coverage, or preserve fractional MSAA coverage with the same world-anchored rank phase and aggregate its unresolved mean into the turf. Fractional width gives continuous geometry even without TAA. Offset from the bent centreline with the transported side frame. A root can have two barycentric ground normals along the cell diagonal; use the geometric triangle height and a filtered shading normal. Fade opposing wake contributions by age and add before normalizing bend. Trail topology and signed wind stay in world metres.

## Cloud passes and history

The complete runnable sky is in `probe/cloud.gdshader`. Its companion `probe/cloud.gdshaderinc` exports `cloud_shadow(world_position)` for any terrain, plant or creature receiver; `probe/receiver.gdshader` uses exactly that include. Bind one `weather` RG8 linear repeating texture, unit `to_sun`, integrated `advection_m`, linear `solar_rgb`, sky colours, BASE and THICK. Integrate displacement from the simulated clock. Setting displacement to instantaneous velocity × elapsed time causes clouds to jump when wind changes. On a time seek restore from the epoch or invalidate history. `AT_CUBEMAP_PASS` uses the cheaper proxy and `AT_QUARTER_RES_PASS` integrates 12 midpoint samples. Composite premultiplied subpass RGB with (1−alpha)×clear_sky. Below μ=.35 generate 256² shadow texels with four intervals × three Gauss nodes; blend to the three-node result across [.35,.5]. Cover the actual receiver footprint plus projected height offsets. The flat ground can fetch one filtered texel. Reconstruct the plane point from the *actual* Y on trees and creatures. When μₛ≤0 the sun energy is zero.

A 4.4 sky shader has no previous-frame attachment, scene depth or camera motion vectors. `QUARTER_RES_COLOR` is a subpass of the same frame. For temporal accumulation schedule a custom RD quarter-resolution march/resolve in a per-view `CompositorEffect` at `EFFECT_CALLBACK_TYPE_POST_SKY` on the render thread. Use the clear-sky shader in the visible sky path when this effect owns clouds. Mix sky pixels only where reversed-Z scene depth is clear; use the resolved depth for MSAA edges. Preserve foreground geometry and the reflection proxy. A sky subpass by itself remains the cheap complete path for cameras without that effect.

The runnable RD prototype is in `probe/temporal.gd`, `history.glsl.txt`, and `cloud_composite.glsl.txt`; it shares `march.gdshaderinc` with the sky shader. In a moving camera test its full weather viewport measured .115 ms median/.117 ms p95. Its two compute dispatches measured .034080 ms p95. The fixture uses a single symmetric perspective view, fixed viewport size, constant drift, and ±.10 local history clamp. Production should obtain per-eye matrices, persist/recreate resources by viewport size, pass real simulation displacement, recycle uniform sets/buffers, and apply the neighborhood clamp below. Godot 4.4.1 `RenderSceneData.get_cam_projection()` on this Vulkan path already returns a negative Y scale; flipping Y again mirrors the ray and removes clouds from the visible sky. The paired GPU images confirmed the final projection.

A temporal resolve can march twelve jittered strata on each updated pixel. Jitter uses a deterministic subpixel sequence with one shared offset within the ray. Keep the current clouds' premultiplied (C,A), with A=Σwᵢ=1−T, wᵢ=Tbefore(1−exp(−σᵢΔs)). The representative point is P=eye+view Σwᵢtᵢ/max(A,ε). With Δwind=advection_now−advection_prev the prior world anchor is P−(Δwind.x,0,Δwind.y). Project by the previous **rendered** projection × view, including its jitter. If using a stored stable projection instead, apply the previous jitter correction once. Use the old representative position or distance to reject occlusion changes, then clamp the history to a current 3×3 neighborhood in linear premultiplied values. Example compute kernel body (GLSL 450, UV convention matched to the bound view projections):

```glsl
vec4 clip = previous_view_projection * vec4(P - vec3(wind_delta.x,0,wind_delta.y),1);
vec2 old_uv = clip.xy / max(clip.w,1e-5) * ndc_to_uv_scale + vec2(.5);
bool on_screen = clip.w>0 && all(greaterThanEqual(old_uv,vec2(0))) &&
                 all(lessThan(old_uv,vec2(1)));
vec4 h = textureLod(history_rgba,clamp(old_uv,0.0,1.0),0);
float old_d = textureLod(history_distance,clamp(old_uv,0.0,1.0),0).r;
float expected = length(P - vec3(wind_delta.x,0,wind_delta.y) - previous_eye);
float reliable = float(history_valid && on_screen && cur.a>0.01) *
                 (1.0-smoothstep(.04,.15,abs(cur.a-h.a))) *
                 (1.0-smoothstep(.03,.12,abs(expected-old_d)/max(50.0,expected)));
vec4 resolved = mix(cur,clamp(h,neighbourhood_min,neighbourhood_max),.82*reliable);
```

Reset on a camera cut, texture resize, large phase reversal, scene change or time discontinuity. At quarter dimensions there are 230,400 pixels. Two RGBA16F+R16F history pairs take 4,608,000 B, a raw current pair takes another 2,304,000 B if resolving in a separate pass. Local shared memory reduces 3×3 reads. Do not read/write the same texture in one dispatch. Transition current-write→resolve-read and resolve-write→composite-read. Allocate within the .70 ms cloud/air envelope, provisionally .20 ms sky/receivers, .20 ms history/upsample, .10 ms shadow/IBL refresh and .20 ms aerial/variance. Gate on p95 below .8 ms even on update frames. The measured native sky path costs are in the findings. Thin broken clouds can have multiple depths on the same pixel: lower history weight for large depth variance. Full-resolution edge-aware upsampling and rejection at near silhouettes prevent sky bleeding into trees.

## Hero-kit vertex contract

Author a rooted graph for each module with parent joint, attach station, rest tangent, rest length, ring phase, circumferential coordinate, terminal rank and leaf-band eligibility. The current `UV2` and `CUSTOM0` have live meanings. Add `CUSTOM1` for (joint index, longitudinal station, cosφ, sinφ), and `CUSTOM2` or a meshlet lookup for tip/leaf support and rest UV distances. Use stable IDs in the existing flora page. Store two endpoints and parallel-transport quaternions per axial section in a separate hero-only texture or buffer. Orthogonalize/interpolate frames, correct quaternion signs before normalized blending; SLERP for large angular differences. R16 floats in local plant metres preserve millimetre detail better than absolute world coordinates. Keep geometry in the instance frame; use uniform instance scale or the proper inverse transpose. The original branch ID stays fixed across alpha fades.

```glsl
// P0/P1 are solved endpoints, T,N,B are a transported orthonormal frame.
// r0,r1 are the radii at this internode's stations.
vec3 ring_position(vec3 P0, vec3 P1, vec3 N, vec3 B, vec2 phase,
                   float station, float r0, float r1) {
    return mix(P0,P1,station) + mix(r0,r1,station)*(phase.x*N+phase.y*B);
}
vec3 tapered_normal(vec3 axis, vec3 radial, float l, float r0, float r1) {
    return normalize(radial-axis*((r1-r0)/max(l,0.00001)));
}
float pipe_radius(float parent_out, float child_weight, float total_weight, float n) {
    if (total_weight<=0.0 || child_weight<=0.0) { return 0.0; }
    return parent_out*pow(child_weight/total_weight,1.0/n);
}
```

At a fork solve positive child weights with a reserved main continuation, then apply the pipe relation. At zero stem count omit all wood. Sample the terrain triangle at the actual ring/toe XZ before solving the root collar. Carry rest grain length over bent segments. Leaf clusters spend exact/partial displayed band area. A wiped-out band and a ripe fruit count of zero can immediately hide those parts. Use a capped crossfade for topology changes if required for the silhouette. No crown mesh scaling step follows the solved radii and frames.

## Reproduce the measurements

From the worktree root, generate the weather bytes and run all numerical checks:

```sh
python3 analysis/aaa_graphics_math/verify_math.py --write-atlas
```

With the existing WSL/Windows install, launch the independent project on the native GPU. The small outer window contains a fixed 2560×1440 SubViewport. The last user argument is the optional PNG destination. The probe also writes -weather and -history siblings at that destination for same-pose comparison. The one-frame coverage compute pass sums additive depth-disabled blade fragments outside the timed warm-up/sample blocks.

```sh
mkdir -p /home/karolito/evolution/.local/aaa_graphics_math
WIN_PATH=$(wslpath -w "$PWD/analysis/aaa_graphics_math/probe")
SHOT=$(wslpath -w /home/karolito/evolution/.local/aaa_graphics_math/probe.png)
cd /mnt/c/tools/godot
./Godot_v4.4.1-stable_win64_console.exe --path "$WIN_PATH" --rendering-method forward_plus --rendering-driver vulkan --resolution 480x270 --disable-vsync -- "$SHOT" < /dev/null
```

For the game integration measure the same fixed camera in a clearing, an understory trail, a grazing animal against the sun, a ridge facing an occluded neighboring valley, a fast pan across a tile boundary, a rain/low-sun sky and a large crown death. Capture paired GPU timings with bootstrap shader compilation excluded. Track worst commit frame, steady p50/p95, per-distance blade count, depth/shadow passes, root penetration, irradiance and direct visibility as separate debug outputs. Test pause, rewind and high simulation speed. A matching headless digest before/after establishes presentation isolation when the snapshot projection reaches production.
