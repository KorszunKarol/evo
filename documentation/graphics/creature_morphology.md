# Creature morphology: gene-to-visual contract

Status: **superseded for topology** by the evolvable
[body plan](../simulation/body_plan.md). Segments and leg pairs now mutate, so
the stateless six-archetype classifier and the mutation-stability invariant
below no longer hold. Renderers should draw the snapshot body plan directly.
The coat, density relief, eye and jaw rules remain valid art guidance.
Originally a renderer implementation contract, calibrated on the default
`product_viewer` [census](data/genome_census_seed_default.json).
The [distribution summary](genome_census_summary.md) records the measurements.
This document defines visual interpretation; it adds no simulation behaviour,
locomotion abilities, damage resistance or sensory abilities.

## Boundary and source fields

Godot consumes `CreatureRenderInstance` values. It must never access the ECS or
`GenomeStorage`. `CreatureVisualTraits` is the art input; genome IDs identify
immutable inputs for mesh caching, not appearance seeds. All constants below are
fixed art conventions applied to measured traits, with no random draws.

| Visible property | Authoritative input | Snapshot input |
|---|---|---|
| Body family | `body.shape` (0 sphere, 1 capsule, 2 box) | `visual_traits.body_family` |
| Leg count, stance, body proportions | Realized collider full dimensions | `body_length`, `body_height`, `body_width` |
| Density, skin relief | `cached.trait_latent[2]` | `density = clamp((latent[2]+1)/2,0,1)` |
| Head scale, eyes | `cached.trait_latent[6]` | `brain_complexity = clamp(latent[6],0,1)` |
| Jaws or muzzle | Runtime `DietComponent.type` | `diet` / `diet_visual_class` (0 herbivore, 1 carnivore) |
| Coat hue and markings | Heritable `body.color` RGB | `genome_color_r/g/b` |
| Placement, contact height | Transform and collider | `position`, `heading`, `ground_clearance` |
| Motion and gait phase | Motion and fixed simulation time | `velocity`, snapshot `sim_time` |

`generation` is genome metadata, not an ornament or age indicator. Current
asexual mutation can leave it behind runtime lineage depth. `species_id`,
`species_visual_class`, entity IDs and genome hashes must not affect anatomy or
coat. The old `limb_count_hint=4` is a placeholder; use the rules below.
`pattern_seed` is a quantized colour key, not permission to randomize markings.

Let `L=body_length`, `H=body_height`, `W=body_width`, in simulation world units.
These are full dimensions: L is the larger horizontal extent, W the smaller.
Local +X is forward along `heading`; local Y is up. They describe an outer
anatomical envelope, including legs and relief. They already come from the
collider; never multiply them by `visual_traits.size` again. That lifecycle field
currently does not resize colliders. If physical growth is introduced, revise
both this contract and topology classification rather than silently scaling
visuals independently.

## Archetypes, topology and gait

Use `A=H/L` and the exact comparisons below. Do not recompute thresholds from the
current population: a birth or death must not change another creature's body.

| Genome shape | Measured condition | Archetype | Legs | Gait | Counts at 60 / 120 / 300 s |
|---|---|---|---:|---|---|
| Sphere | `L < 0.70` | Compact crawler | 6 | Tripod | 16 / 26 / 6 |
| Sphere | `L >= 0.70` | Broad crawler | 8 | Wave | 16 / 28 / 15 |
| Capsule | `A >= 4.00` | Stilt wader | 2 | Alternating | 15 / 37 / 9 |
| Capsule | `A < 4.00` | Upright stalker | 2 | Alternating | 25 / 42 / 43 |
| Box | `A >= 1.00` | Upright grazer | 4 | Trot | 8 / 24 / 12 |
| Box | `A < 1.00` | Low hexapod grazer | 6 | Tripod | 13 / 23 / 9 |

“Grazer” names the silhouette; a carnivorous box still gets jaws from its actual
diet. Sphere diameter 0.70 is near the measured sphere median. Capsule aspect
4.00 splits the dominant ~3.7–4.0 cluster from taller forms. Box aspect 1.00
separates squat from upright bodies near the observed median. Every archetype
exists at every sampled time; these are calibrated presentation choices, not
claims of biological categories.

**Mutation stability invariant:** current `genome_ops.cpp::mutate` changes density,
colour and neural parameters but never `body.size`. Its existing shape-flip
mutation alone changes `body.shape`. Crossover clones the chosen body donor's
whole body, including shape and size. Thus parameter mutation cannot cross any
of these topology thresholds; offspring inherit their body donor's archetype.
Sexual reproduction may inherit either parent's existing archetype; that is
inheritance, not a newly invented archetype. Density and brain complexity must
never select leg count or gait. No hysteresis state is needed under these
current rules. A mutation regression test protects the size invariant.

If future size mutation, collider deformation or growth would cross a threshold,
this stateless classifier is no longer valid. First store the established
archetype as inherited simulation metadata, copy it from the body donor, and
re-evaluate it only at founder creation or an actual shape-flip event. Expose
that resolved value in snapshots. Per-viewer hysteresis is insufficient: it
makes appearance depend on camera history and cannot guarantee lineage stability.

## Proportions and locomotion

Use the collider envelope directly. Centre it at snapshot position; the foot
plane is `position.y-ground_clearance`. Keep visible anatomy inside that envelope
apart from transient stride motion; render meshes never redefine collisions.
The current GDExtension packed motion row already exports foot-plane Y rather
than centre Y; do not subtract clearance a second time when consuming that row.
Sphere crawlers retain a round, low torso; stilt waders have two long legs, a
slim vertical torso, long neck and small head on top (heron/crane silhouette);
upright stalkers have two powerful legs, a torso tilted forward 20–30 degrees
and a counterweight tail inside the envelope (theropod/kangaroo silhouette);
box grazers retain broad, squared shoulders with rounded joints.
Both capsule archetypes are upright bipeds because CapsuleY colliders are vertical.
Do not replace variable proportions with a single uniformly scaled prefab.

Use leg reach `0.30*H` for crawlers, `0.40*H` for quadrupeds/hexapod grazers and
`0.55*H` for stilt waders and `0.40*H` for upright stalkers. Reserve the remaining height for trunk/head. Pair roots
bilaterally at `z=±0.25*W`; distribute pairs uniformly along `[-0.30*L,0.30*L]`.
The biped has one pair under the pelvis. Torso cross sections and head allocation
must fit the remaining envelope; legs taper with W rather than a universal
world-space thickness. Shape determines silhouette; density adds surface relief,
not a different skeleton.

Number each side's legs front to rear, left `Li`, right `Ri` (zero based).
Phase offsets, in cycles:

- Alternating (both capsule archetypes): L0=0, R0=0.5; upright stalker duty factor 0.50.
- Trot: L0/R1=0, R0/L1=0.5.
- Tripod: L0/L2/R1=0, R0/R2/L1=0.5.
- Eight-leg wave: `Li=i/4`, `Ri=(i/4+0.5) mod 1`; duty factor 0.75.

Use duty factor 0.60 for the other gaits except the upright stalker (0.50). Accumulate travelled horizontal distance
from adjacent snapshots in simulation time; phase advances by distance divided
by `0.8*L`. Stride amplitude ramps from zero to `0.18*L` as `speed/L` rises from
0 to 1 per second (clamped). Ground-contact stance moves feet backwards relative
to the body; swing lifts them smoothly by at most `0.12*H`. No idle walk cycle,
ID-seeded phase or wall-clock motion. Reset accumulated phase on replay reset or
teleport; interpolate snapshots for smooth render frames. Freeze gait on pause.
These are visible consequences of actual motion, not autonomous AI animation.

## Density: soft tissue, plates and spines

Use `D=visual_traits.density`. It encodes density 100–1500 kg/m³ linearly;
it is not density divided by 1500. In the census D spans 0.116–0.550, so a
threshold like 0.8 would produce no armour relief.

Nominal classes: soft for `D<0.25` (450 kg/m³), plates for `0.25<=D<0.42`
(450–688 kg/m³), spined plates for `D>=0.42`. Counts are
28/43/22 at 60 s, 68/82/30 at 120 s and 30/49/15 at 300 s.

Avoid abrupt mesh swaps: let `smoothstep(a,b,x)` be the cubic Hermite ramp,
zero below a and one above b. Plate relief weight is `smoothstep(0.22,0.28,D)`;
spine growth weight is `smoothstep(0.39,0.45,D)`. Maintain one longitudinal plate
per leg-pair segment, mirrored around the dorsal axis. Maximum plate thickness
is `0.04*min(L,H,W)` times plate weight; each segment's dorsal spine grows to
`0.12*H` times spine weight. Reserve this space within the envelope. Low density
retains smooth skin with no free-standing ornament. Density changes relief
continuously and never changes the six body archetypes. Do not imply these
visual plates grant unmodelled combat bonuses.

## Brain complexity: head and eyes

`C=brain_complexity=tanh(0.35*log1p(brain_params))`. This transform is heavily
saturated in the measured population (brain parameters 2712–20526); use C
directly with calibrated thresholds, not 0.33/0.66.

Head size factor `B=clamp((C-0.992)/0.0065,0,1)`; head linear dimensions grow
continuously from `0.12` to `0.20` of the corresponding L/H/W envelope axis as
B rises. Place the head at the leading end of the torso for crawlers/grazers,
and at its top-leading end for bipeds; keep it within the envelope.

| Complexity | Nominal eyes | Counts at 60 / 120 / 300 s |
|---|---:|---|
| `C < 0.9955` | 2 | 26 / 36 / 13 |
| `0.9955 <= C < 0.9975` | 4 | 48 / 90 / 53 |
| `C >= 0.9975` | 6 | 19 / 54 / 28 |

Eyes are bilateral pairs. The first pair always exists; the second pair grows
with `smoothstep(0.9953,0.9957,C)`, the third with
`smoothstep(0.9973,0.9977,C)`. Nominal eye counts describe midpoint classes;
transition pairs grow continuously from zero rather than pop. Lay successive
pairs from front to rear along the head, equally spaced within its leading
60%. Eye radius is 0.08 of head width times pair growth. No random eye placement,
glow, or assertions of actual visual acuity from eye count.

## Diet: jaws or muzzle

Herbivore (`diet=0`): broad closed muzzle, width `0.65*head_width`, depth
`0.25*head_length`. Carnivore (`diet=1`): two opposed jaw lobes, combined width
`0.50*head_width`, depth `0.40*head_length`. Both fit within the head envelope.
Use these proportions on every body plan; shape does not override diet.
Snapshots currently lack a feeding/attack action phase, so mouths remain at rest.
Do not manufacture chewing or biting events from speed or IDs.

## Heritable coat

Clamp genome RGB to [0,1], then use Godot `Color` RGB/HSV conversion. All hue
arithmetic below is in degrees. This continuous pigment map retains hue order and
pulls colours toward ochre/brown (30), olive (100) and slate (210), with no species
or identity inputs.

Unwrap hue into `[30,390)`. Choose adjacent anchors `(a,b)` from
`(30,100)`, `(100,210)`, `(210,390)`; 390 is 30 on the next revolution.
Set `t=(h-a)/(b-a)`, `e=a+(b-a)*smoothstep(0.35,0.65,t)` and
`h'=(0.45*h+0.55*e) mod 360`. This is the continuous version of the requested
nearest-earth-anchor pull: hard nearest-anchor selection would jump at each
midpoint. The cubic transition keeps parents and children with nearby hues
nearby, including across the 360/0 seam. Its hue derivative is bounded by 3.20.

Set `g=smoothstep(0,0.08,S)*smoothstep(0,0.08,V)`,
`S'=g*(0.12+0.33*S)` and `V'=0.18+0.42*V`, then convert back to RGB.
Outside the near-grey/near-black bands, the requested saturation/value formula
is exact. The fade is necessary: a nonzero saturation intercept combined with
an achromatic exception is discontinuous at grey and black. Achromatic genomes
remain achromatic. The complete map is continuous on the closed RGB cube,
with `S'<=0.45` and `0.18<=V'<=0.60`.

The following reproducible swatches are live-creature genome colours sorted by
raw HSV hue at each census tick; each quantile selects the nearest actual row
at `round((n-1)*p)`, rather than constructing an artificial channelwise colour.
Hex triplets are sRGB display swatches, rounded to 8-bit channels. Old is the
previous HSV clamp; pigment is the new mapping. This is a paired colour
comparison, not a new population distribution estimate.

| Tick | Hue rank | Sorted index / n | Genome | Old coat | Pigment coat |
|---:|---|---:|---|---|---|
| 3600 | P10 | 9/93 | `#89855d` | `#89855d` | `#676050` |
| 3600 | P50 | 46/93 | `#3b9b42` | `#3b9b42` | `#506f4b` |
| 3600 | P90 | 83/93 | `#b785a8` | `#b785a8` | `#7b6166` |
| 7200 | P10 | 18/180 | `#b7bb49` | `#b7bb49` | `#7d7b55` |
| 7200 | P50 | 90/180 | `#10dfa4` | `#47cca6` | `#508c8a` |
| 7200 | P90 | 161/180 | `#a43c7a` | `#a43c7a` | `#734d4d` |
| 18000 | P10 | 9/94 | `#af9055` | `#af9055` | `#776855` |
| 18000 | P50 | 46/94 | `#82e59e` | `#73cc8c` | `#6b8e69` |
| 18000 | P90 | 84/94 | `#972859` | `#973560` | `#6d4946` |

Energy dulling remains a separate transient CPU operation after pigment mapping.
Geometry-driven countershading and fixed, unseeded object-space triplanar mottling
modulate the inherited pigment; they never choose a colour family. Extremities
are slightly darker. Density relief uses darker keratin-like tones of the same
hue. Skin roughness is 0.60–0.85; shell roughness is 0.35–0.50, with soft-skin
backlight fading as shell relief grows. No wall-clock or seeded pattern motion
is permitted. `pattern_seed`, genome hashes, IDs and species remain forbidden
appearance inputs.

## Acceptance and implementation limits

Render the six archetypes using the counts above as the default-seed reference.
Verify equal genome inputs produce equal geometry/materials across IDs and
species. Hold shape/size constant while perturbing colour, density and brain:
coat, relief and eyes must change continuously without any leg/gait change.
Verify crossover preserves the body donor's silhouette, pause freezes gait, and
camera distance/LOD preserves topology and colour. LOD may simplify geometry
but must not change scientific state.

The sim-lane delivery supplies snapshot fields, raw census and this contract.
Procedural meshes, gait animation and eye/relief blending are graphics-lane
work; they have not been implemented or visually validated here. The Linux
extension builds against the expanded C++ snapshot; binaries using this struct
must be rebuilt together. Existing GDExtension consumers must explicitly forward
the new trait values before a Godot script can use them.
