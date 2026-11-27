# Raw optical perception and coevolution

Six matched spatial experiments started with 384 animals each. With inheritable body color and a limited retina, all six food webs remained occupied after 900 ecological rounds. The late census averaged **414.4 animals**. Across all six runs, ten-round censuses ranged from 249 to 488 and 98.35% lay between 300 and 500. Prey evolved toward the local background. Moving the same prey appearance to the other habitat increased its probability of detection by **14.23 percentage points**. Predators changed which prey colors survived, and changing the prey spectrum changed which predator receptors spread.

The physical assumption that makes the result possible is quite specific. An animal must partition a fixed reflective coating between two visible bands. An eye must partition a fixed optical aperture and a second, independently allocated detector stage between those bands. A separate common middle-band channel gives founders access to gross contrast. Every signal available at a distance comes from visible pixels.

## Matched experiments

The six evaluation seeds were 149, 283, 419, 557, 683 and 821. The earlier development runs used different seeds. Each treatment shares founder positions, genetic draws, soil and lighting with its same-seed pair. Treatments that clamp a trait override only that expressed trait. The physical action order is shuffled from a tick-keyed stream. Animal randomness is keyed by world seed, tick and stable animal ID. Once different animals survive, their descendants and contact histories can diverge.

Here pp denotes percentage points. The following values average the censuses at rounds 450 through 900 within each run, then give each seed equal weight. The drift control redraws each newborn grazer’s visible coating independently of its inherited color genes. The redraw lasts for its lifetime, so selection can still sort phenotypes within a generation. Free eyes receive an independent full-band observation in each spectral band for the same energy charge. Population size, encounter geometry, food, mutation and contact mechanics follow the same rules in all three arms.

| Measurement | Coupled evolution | Color drift | Free two-band eye |
|---|---:|---:|---:|
| Animals, including predators | 414.4 | 379.5 | 356.8 |
| Predators | 35.8 | 38.7 | 36.8 |
| Both guilds alive at round 900 | 6/6 | 6/6 | 6/6 |
| Absolute error of **visible** green albedo against home patch | 0.1667 | 0.2616 | 0.2659 |
| Green albedo difference, light-patch prey minus dark-patch prey | 0.2532 | 0.0173 | 0.0192 |
| Silent prey exposure, identical to the blank-ground response | 31.15% | 19.43% | 0.87% |
| Absolute detection gap between two resident predator eyes | 28.69 pp | 18.26 pp | 0.00 pp |
| Extra detection after a reciprocal habitat transplant | 14.23 pp | 0.99 pp | 0.05 pp |
| Spectral detection of past prey minus future prey | +1.322 pp | +0.019 pp | +0.005 pp |
| Change in mean prey pigment gene per ten lineage generations | 0.146 | 0.088 | 0.084 |
| Change in mean predator receptor gene per ten lineage generations | 0.269 | 0.180 | 0.170 |

**Background matching.** Founders had mean home error 0.2648 and a light-minus-dark difference of 0.0095. For each habitat, error is the mean absolute albedo difference. The two habitats have equal weight. Coupled evolution improved visible error over drift in every seed, by 0.0853–0.0993, and increased the habitat split by 0.2157–0.2536. In drift, the inherited, unexpressed green gene had home error 0.2832 and a split of −0.0201. The transplant holds the prey, eye distribution, foreground geometry and green receptor constant and changes only the surrounding patch. This rules out a purely demographic interpretation of the observed color difference.

**Reciprocal selection.** With only the predator eye clamped, mean prey red allocation was 0.6600 against blue-only eyes and 0.3482 against red-only eyes. With only prey expression clamped, predator red allocation was 0.7796 against red prey and 0.2031 against blue prey. Each contrast had the predicted sign in **6/6 paired seeds**. The paired ranges were 0.2193–0.3591 and 0.4708–0.6945, respectively. These measurements average rounds 140–180. The clamps are interventions used to identify causal directions. Every birth in these arms still requires a surviving parent with enough energy.

**Time-shift assay.** At every tenth round from 180 to 870, cross the living eyes at time `t` with the prey colors at `t−30` and `t+30`. Standardize the green background to each prey's green, keep coverage at one, and average over all predator–prey pairs analytically. For a limited eye, ensemble detection is `E[q²]E[C_R] + E[(1−q)²]E[C_B]`. Free eyes instead use `E[C_R+C_B−C_RC_B]`. The six coupled past-minus-future differences in probability were 0.01975, 0.01487, 0.02653, 0.00742, 0.00526 and 0.00548. The trend measures how subsequent prey escaped the historical eye. The reciprocal clamps distinguish that effect from a one-way environmental trend. The turnover rows sum absolute changes between twelve successive 60-round trait means and scale by the change in mean lineage depth. Free eyes express full bandwidth throughout, even as their unused allocation genes drift. The runs support finite-horizon Red Queen dynamics. A permanent limit cycle, warning coloration and Batesian mimicry remain open. The time-shift design follows Gaba and Ebert. [Time-shift experiments as a tool to study antagonistic coevolution](https://doi.org/10.1016/j.tree.2008.11.005)

**Confusion.** A single full-coverage exposure of a resident prey is compared to a locally uniform, static ground patch. The blank always yields six zeros. The silent fraction is the exact probability that the complete prey readout yields those same six zeros, averaged over resident eyes and prey. Equal-prior optimal blank-versus-prey classification error is half that fraction. The observer gap is the mean absolute difference in detection probability on *the same prey* between the 10th- and 90th-percentile allocations among resident hunters. The free-eye green channel and all three downstream measurements still operate. Removing the red/blue trade-off alone erased the observer gap, and reduced silence by 26.64–34.73 percentage points in the paired seeds.

![Matched habitat measurements and a coupled evolutionary trajectory](optics_results.png)

Dots in the upper panel are independent seeds. The lower panel follows the first evaluation seed. The spectral trajectory can change direction while local background matching remains beneficial.

## Optical law

**Visible material.** Use linear-light RGB for a three-band visible world. For the reflective animal coating, let `p,g,a∈[0,1]` specify red allocation, middle-band reflectance gene and stripe contrast. Write `G=0.10+0.68g` and `δ=a min(p,1−p)`. Two equal-area stripes use `p₊=p+δ` and `p₋=p−δ`. Their respective albedos are

$$
A_\pm=(0.12+0.64p_\pm,\ G,\ 0.12+0.64(1-p_\pm)).
$$

Both satisfy `R+B=0.88`. They model two complementary reflective pigments at fixed total coverage. The middle-band reflectance describes the absorption of the same amount of material. Green habitat backgrounds are `(0.12,H,0.12)` with `H∈{0.18,0.70}`. A full plant in the arena adds up to 0.28 to its substrate's green. No color, material parameter or stripe phase encodes edibility, defense, relatedness or current reserve. Arbitrary terrain and plant RGB can enter the detector. The fixed coating constraint applies to the animal material family in this experiment.

**Image formation.** Sample two visible center taps `A₁,A₂`, a visible local surround `B` and the previous registered radiance `V` of the first tap. Read coverage `f∈[0,1]` and angular bin fraction `ω` from projected geometry. Let `Yⱼ=B+f(Aⱼ−B)`. The bench compares the same retinal pixel across successive frames. The ecology uses the preceding ground-cell image, a simple world-registered retina. Its coat lies in the middle of a cell with a visible ground rim. A surround sampled from underneath an opaque surface would give the observer privileged information and must be excluded.

Take contrast scales `s=(0.64,0.28,0.64)`. Define the two-tap response per visible band

$$
x_{ji}=\operatorname{clip}_{[0,1]}(f|A_{ji}-B_i|/s_i),
\qquad C_i=1-(1-x_{1i})(1-x_{2i}).
$$

This is the probability that at least one of two conditionally independent contrast samples registers. It is increasing and saturating. The number of spectral coordinates is three at every tap. The six brain values below are the complete per-ray output.

**Finite retina.** The heritable eye allocation `q∈[0,1]` assigns fractions `q,1−q` of both a collection stage and an independently mixed matching detector stage to red and blue. A usable pair has probability `q²` or `(1−q)²`. Mismatched pairs use the exposure. With independent uniform tickets `U,W∈[0,1)`, set

$$
e_R=[U<q^2C_R],\quad e_B=[U\ge 1-(1-q)^2C_B],\quad e_G=[W<0.78C_G].
$$

At most one chromatic event and one green event fit in an exposure. A single fixed common-band detector supplies contrast to founders of every diet. It also makes poor local green matching costly. The independent matching stages and their squared efficiencies are design assumptions. Biological receptor noise motivates an observer-specific threshold, but these equations are a deliberately discrete optical model. [Vorobyev and Osorio on receptor noise](https://doi.org/10.1098/rspb.1998.0302)

With `dₑ(X,Y)=clip(maxᵢ eᵢ |Xᵢ−Yᵢ|/sᵢ)` and `Q(x)=round(255 clip(x))/255`, the array supplied to a single ray is

$$
(e_R,e_G,e_B,\ Q(d_e(Y_1,Y_2)),\ Q(d_e(Y_1,V)),\
 Q(\omega[d_e(Y_1,B)+d_e(Y_2,B)]/2)).
$$

The final three channels measure visible texture, temporal change including motion, and contrast-supported angular extent. An invisible silhouette leaves all three at zero even if its underlying modeled speed or radius is large. Moving a matched animal across a different background can create a real edge. Two subpixels, fixed integration time and eight-bit secondary outputs bound resolution. There are at most `6·256³` possible words in a limited-eye exposure, under 27 bits. Independent exposures can accumulate evidence about near-matches over time. An exact metamer stays indistinguishable under repeated identical viewing conditions.

**Energy and bandwidth.** Body coating and retina retain 24 and 18 energy units respectively at construction, included in each animal’s consumable structure. Three ecological rays together cost seven units per action. All phenotypes pay this even when nothing is seen. The red and blue allocations repartition the same apparatus. The ablation gives the eye two independent, fully effective chromatic tickets at that same seven-unit charge. For an engine with a variable ray count, debit `7/3` model units per fully sampled ray, carried as integer thirds or a rational accumulator, and schedule funded mirror pairs plus the optional center. Cap ray count, range and samples per tick. Increasing spatial resolution or refresh frequency then consumes more of the animal’s energy. Product units require calibration against the engine’s intake rate.

## Analytic guarantees and adversarial tests

For an unpatterned animal at full coverage with middle-band match, write `F(x)=2x−x²`. Its detection probability is

$$
D(q,p)=q^2 F(p)+(1-q)^2 F(1-p).
$$

The following min–max statements concern the optical contest at fixed geometry. The simulator never evaluates this contest to choose a parent, kill an individual or decide how a trait mutates.

1. **No monomorphic saddle.** At fixed `p`, `D` is convex in `q`, so the best eye attains `max(F(p),F(1−p))` at an endpoint. Its minimum over `p` is **3/4**. At fixed `q`, `D` is concave in `p`, so the best evasive coating attains `min(q²,(1−q)²)` at an endpoint. Its maximum over `q` is **1/4**. A pure saddle would require equality. At the symmetric midpoint both first derivatives vanish, yet switching a prey to an endpoint lowers detection from .375 to .25 and switching the eye to an endpoint raises it to .75. Positive mutational variance matters at this point. For stripes, each `F` gains `δ²`, so a patterned individual cannot improve the minimizer in this two-tap game. Positive pattern costs in this particular assay are a reason to test disruptive patterns against spatially textured surroundings.
2. **Mixed value exactly 1/2.** Equal numbers of red and blue endpoint eyes give `[F(p)+F(1−p)]/2=1/2+p(1−p)≥1/2` against any coating. Equal numbers of endpoint coats give `[q²+(1−q)²]/2≤1/2` against any eye. These attainable bounds meet. A stationary polymorphic equilibrium is possible. Birth mutation, finite population, limited encounters and the measured evolutionary lag determine whether a particular world turns over.
3. **Exact aliases with different physical appearance.** In the light habitat take the static ground `(.12,.70,.12)` and the solid blue coating `(.12,.70,.76)`, both with matching green, geometry and image history. Under `q=1` both yield the identical all-zero law. Under `q=0` the animal gives a blue event with probability one at full coverage, and ground still yields zero. The total-variation distances are **0 and 1**. Any downstream controller receiving only the former eye’s history has identical output laws on the two scenes by composition. Turning the eye changes the discrimination at the same cost and sacrifices its former red discrimination. The C++ equality test uses all six outputs.
4. **Heterogeneous habitat.** For a fixed middle-band reflectance `G` shared between two equally occupied habitats, mean squared mismatch is `(G−.44)²+.0676`. Local reflectances can reach zero in their respective habitats. Equal occupancy is a premise of this bound. A population occupying just one substrate can match its green exactly. The coating sum independently prevents the animal from matching dark red and blue simultaneously in either experimental habitat.

| Adversarial attack | Outcome |
|---|---|
| Give an eye one linear RGB score | At a single uniform tap the linear contest `qp+(1−q)(1−p)` admits `p=q=.5` as a pure saddle. A single scalar also has an entire isoresponse plane. |
| Search for a compromise pigment, eye or stripe | A 1,001 by 1,001 search found minimum simultaneous unilateral regret 0.324766. An independent 81 by 81 by 21 search including stripe contrast found 0.329062 on its coarser grid. Regret is the larger possible unilateral improvement in detection probability, with opposite signs for prey and eye. The proofs above cover the continuum. |
| Add a universally dark, costless coating | Relax the coating sum and choose both excess red and excess blue zero. A static local green match then defeats *every* eye. This is a physical counterexample. A renderer or pigment mutation that admits arbitrary dark RGB invalidates the anti-gray theorem. |
| Buy maximum sensitivity in every band for free | Two independent full-band tickets yield `D_free=1−(1−F(p))(1−F(1−p))=1−p²(1−p)²≥15/16`. The bound increases or stays equal with stripe contrast. Full-band primary records can generate the limited primary record by randomly retaining red, blue or neither with probabilities `q²,(1−q)²,2q(1−q)`. The asymmetric joint law is important for this comparison of information. |
| Infer motion or absolute size from an invisible hit | Raw speed, hit-exists bits, range and time since a typed target was seen all reveal the exact metamer. The mask gates every derivative and angular-support signal. Fractional coverage and an external visible surround keep size tied to image evidence. |
| Saturate or use infinitesimal analog differences | Saturation creates additional aliases. Eight-bit texture, flicker and extent keep numerical precision finite even after an event. Telemetry can retain physical values outside the agent. Repeated measurements consume additional funded exposures. |
| Fake food by reproducing its entire light field | Identical light histories induce identical response laws for **all** eyes. At equal priors the optical classification error is exactly 1/2, independently of signal strength. A costly or inedible lookalike can exploit this. The only general disambiguators are later physical outcomes, another modality, or differences in the actual visible history. No optical law guarantees survival against an arbitrary density of exact decoys. |
| Put all prey on one substrate or let them go extinct | Habitat preference can remove across-patch pressure. Extinction is an absorbing state and a mixed equilibrium can be stationary. The mathematical exclusion is of a pure saddle under the stated physical contest. Finite ecological persistence and reciprocal selection have separate experimental evidence. |

## What founders need

A founder receives physical contrast, can move with random heading and can try a contact stroke. The seeded brain gives the same sign to contrast-driven orienting and biting in both guilds. The eye mount initially points toward the lower stratum for grazers and the upper stratum for hunters. Both strata contain physical surfaces, and the mount mutates. Plant reflectance covaries with available leaf biomass. The suite exposes those priors separately from any claim about semantic-free learning from a blank controller.

| Founder treatment | Grazers / hunters at round 60 | Mean grazer / hunter births by round 60 | Guilds surviving at round 180 |
|---|---:|---:|---|
| Raw eye, generic positive orient-and-bite affinity | 309.0 / 30.8 | 638.5 / 129.3 | Both in 6/6 |
| Same reflex, visual signal zero | 0 / 0 | 0 / 0 | Neither in 6/6 |
| Visual signal zero, unconditional contact stroke | 371.3 / 35.7 | 738.7 / 115.0 | Both in 6/6 |
| Raw eye, symmetric random signed founder affinities | 353.5 / 0 | 428.2 / 3.3 | Grazers in 6/6, hunters in 0/6 |

An ordinary grazer pays 53 energy per action. A full stroke yields `⌊.85·180⌋=153` and an accidental scrape yields `⌊.85·22⌋=18`. With the gated blind reflex a stroke fires with probability .065. Even on an unlimited full leaf its expected gain is only **26.775**. Initial reserves postpone extinction. With the mouth held open, the isolated break-even probability of reaching a full leaf is `53/153=.3464`. For a saturated, centered leaf and the common green event, the stroke probability is `.065+.925·.78=.7865`. The isolated break-even full-leaf encounter probability is **.4268**, taking other encounters to give zero. Crowding, depleted leaves, turning and predators change realized encounter rates. The paired arena determines viability in their presence.

There is no distribution-free visual prior that identifies food. Swap the caloric consequences of two optically identical scenes and a precontact controller must act the same way in both. Sufficient random contact, affordable trial bites and feedback can bootstrap without any optical information. When an unguided founder cannot pay its upkeep in the offered habitat, some correlation between action and positive subsequent intake, or an existing reserve sufficient for adaptation, is necessary. The tested generic reflex is a sufficient physical prior for this arena. These data do not establish uniqueness or a universal minimum number of initialized weights.

## Spatial ecology and energy accounting

The 48×16 torus has a dark and a light half. Each cell has a substrate layer and an above-ground layer. About 72% of cells support plants, independently of habitat color. A finite three-billion-unit light reservoir transfers up to 90 energy units per productive cell per round, with a 260-unit leaf capacity. One macroscopic body can occupy a cell. The shared space and localized birth attempts impose density dependence without a guild quota.

The 320 founder grazers and 64 founder hunters have independent uniform coating, stripe and receptor allocations. Fourteen percent of grazers initially carry armor, independently of color. Armor adds 45 structural units, costs five extra per round and reduces the chance that an enclosing jaw secures a bite from .92 to .50. Its inheritance can flip with probability .012. Grazers convert 85% of a stroke to reserve. Hunters can enclose contacted structures below 540 units, gain 70% of a secured meal and then handle it for two rounds. Structures are 360 or 405 for grazers and 580 for hunters. The optical sensor receives none of these quantities. Each animal pays eight units for locomotion and seven for its retina, plus 38 or 60 units of basal maintenance.

The three rays look left, ahead and right in a randomly oriented local frame. A center ray enters both hemifields. For each side, the compact controller uses `s=max(e_R,e_G,e_B)+.04·pattern+.04·change` after componentwise max pooling. The affinity development rule is `w(x)=sgn(x)max(0,1.35|x|−.52)`. Two mutable, side-tied ligands give `turn=clip₋₁,₁(w(t)(s_L−s_R))` and `strike=clip₀,₁(w(b)(s_L+s_R))`. A turn succeeds with probability `|turn|` in its signed direction. Otherwise the animal reaches forward. The stroke probability is `.065+.925·strike`. Apparent extent is available as a sixth port with zero founder weight in this compact controller. The full engine can develop independent weights for all twelve lateral ports.

A parent with sufficient reserve tries one adjacent cell. It pays the offspring’s entire structural energy and splits its remaining reserve with the child, retaining at least 170 units. Ordinary, armored and hunting offspring therefore require at least 700, 745 and 920 units respectively. Newborns act from the following round. Lifespans range from 40 through 71 rounds. Mutations are centered local steps with rare reflected allocations independent of habitat, diet, other genotypes and measured performance. A leaf, a failed contact, a missed prey and a successful bite can consequently have different effects on the next birth.

Every round checks, with integer arithmetic,

$$
E_{\rm sun}+E_{\rm leaf}+E_{\rm structure}+E_{\rm reserve}+E_{\rm heat}
=E_{\rm initial}.
$$

Respiration, failed assimilation and uneaten carcasses transfer to the heat sink. A successful predator removes exactly the energy it allocates to reserve and heat. The residual was zero in every round of the suite. At round 900 the coupled runs had accumulated means of 10,966 grazer and 1,739 hunter births. Surviving animals had mean lineage depths of 33.1 and 46.2 generations. Herbivore digestion, jaw mechanics and a two-stratum optical environment are part of this microcosm. The experiment addresses the evolution of appearance and perception within that ecology.

## C++ and Godot integration contract

**Version the brain schema.** Define a new `RawOpticsV1` contract with the same 42 inputs and eight outputs and the existing parity table. An explicit version is necessary because the current contract promises never to reuse a port ID within a schema. New worlds opt into the new version at creation. An opt-in save conversion can preserve unrelated affinities and reinitialize the six semantic visual pairs and their behavior probes. Old learned plant/prey wiring has no general inverse to physical color. Historical replay should retain its historical contract identifier. [Brain port definitions](/home/karolito/evolution/sim/include/evolution/sim/brain_contract.h:17)

| V1 L/R slots | Visual evidence | Godot-visible cause |
|---|---|---|
| 12 / 13 | Red-band event | Linear red contrast across the ray footprint |
| 14 / 15 | Common green-band event | Linear green contrast |
| 16 / 17 | Blue-band event | Linear blue contrast |
| 18 / 19 | Detected spatial contrast | Resolved contrast between two material samples |
| 20 / 21 | Detected temporal change | Visible intensity change of the registered pixel |
| 22 / 23 | Detected angular extent | Visible angular support weighted by the observed bands |

The adapter should pass exactly one optical footprint and an expressed receptor to `expose`. Geometry can use depth and stable IDs to choose the nearest visible surface. Resolve equal-depth hits in a stable order shared by the optical scene and the viewer. Use geometric depth or coverage first. Reserve an ID tie-break for optically identical surfaces if the integrated renderer must be invariant under ID permutation. The evidence calculation accepts neither ID nor category. For a strict bound use an optical cell representation at declared resolution, with one front surface per cell and a finite march of at most `M` cells. The benchmark sets `M=12`. Building this field costs `O(cells + inserted surface cells)` per update. Reading a ray costs `O(M)` with fixed `M` and constant scratch, including candidate visibility. Unbounded EnTT neighbor lists have a density-dependent cost. The current 1–64-ray engine geometry can alternatively supply prepared footprints, provided that cost is profiled independently. [Nearest-hit logic](/home/karolito/evolution/sim/src/perception/vision_system.cpp:82) · [Ray count and spacing](/home/karolito/evolution/sim/src/perception/vision_system.cpp:196)

**Bilateral behavior.** For ray `i` of `n`, set `u=2i−(n−1)`. Pool by componentwise max into left when `u≥0` and right when `u≤0`. Put a single ray at zero azimuth. Build all other directions as explicit reflected pairs. Key the random ticket by stable eye ID, tick, `min(i,n−1−i)` and detector stage. For each mirrored ray the same visible inputs receive the same noise realization. Reflection exchanges max pools, preserves the summed strike drive and negates the turn drive. The proof applies to every image including odd and even fields and all-zero responses. A compact six-component array per side suffices. The project’s existing canopy sampler gives the corresponding left convention. [Hemifield convention](/home/karolito/evolution/sim/src/perception/vision_system.cpp:827)

Compile founder afferents for shared physical salience using symmetric dimensions for strike and antisymmetric dimensions for turn. Mutation can adjust each band, including reversing its sign. Keep left gene ownership and derive the right ligand by `ReflectionSign`. Use canonical pair sums/differences before any floating-point reduction that requires bit-exact whole-brain parity. Rebaseline the signature probes currently stimulating `VisPlant`, `VisSmallAnimal` and `VisLargeAnimal`. Replace probes by material, illumination and reflection fixtures. [Affinity compilation](/home/karolito/evolution/sim/src/genetics/brain_affinity.cpp:307) · [Probes](/home/karolito/evolution/sim/src/genetics/brain_affinity.cpp:390) · [Mirroring and founder wiring](/home/karolito/evolution/sim/src/genetics/brain_affinity.cpp:424)

**Close the parallel visual routes.** The current ray records an energy fraction. Other paths identify huntable herbivores, nearby ready mates, pursuit targets and diet-conditioned canopy concealment. In V1 these must give way to optical transmittance, radiance and blind actuation toward a direction. Keep hit IDs in engine geometry/debug storage only. Disable typed nearest-food, prey/threat, tracking and visual memory summaries anywhere they feed agents or targeting. Make slots 10 and 41 describe actual immediate mouth contact or zero them in an optical-only microcosm. Typed olfaction and other nonvisual senses should be disabled for the visual falsification. Where 24–26 express visual canopy, feed measured overhead irradiance or visible attenuation and provide the corresponding viewer lighting. Do not infer canopy hiding differently according to the observer’s diet. [Plant visibility and food summaries](/home/karolito/evolution/sim/src/perception/vision_system.cpp:423) · [Diet-conditioned hiding](/home/karolito/evolution/sim/src/perception/vision_system.cpp:728) · [Prey identity and pursuit](/home/karolito/evolution/sim/src/perception/vision_system.cpp:792)

**Data ownership.** The following proposed product types keep body physics out of the optical kernel. Core-owned asset and genome data supply appearance, ray geometry supplies radiance and projected coverage, and the retina owns history and exposure tickets. Godot consumes the same expressed material from a snapshot. The standalone experiment uses doubles for genetic values. A product implementation can quantize the four proposed fields on mutation and serialize the chosen representation as part of the schema.

~~~cpp
struct OpticalGenomeV1 {
    uint16_t red_pigment, middle_albedo, stripe_contrast, red_receptor;
}; // each decoded as raw / 65535
struct OpticalFootprintV1 {
    LinearRGB center[2], visible_surround, previous_visible_center;
    float projected_coverage, angular_bin_fraction;
};
using OpticalPorts = std::array<uint8_t, 6>; // booleans encoded 0/255
OpticalPorts expose(const OpticalFootprintV1&, const ExpressedRetina&, ExposureTickets);
~~~

The arena's eye elevation, two mutable controller ligands and armored structure belong to the mount, brain and body respectively. A different locomotion system only has to provide visible projected shape and pose. Surface movement enters through radiance history. Keep one prior radiance triple per eye/ray and initialize it to the current sample on eye creation or layout change. Share world lighting, geometric UV, scale, stripe axis and low-pass filtering between the optical sampler and renderer. Body and terrain tags can still own physical contact outcomes downstream of an attempted bite.

**Shader mapping.** For every covered patch, use a reflection-even stripe coordinate such as the normalized longitudinal coordinate `u`. A fixed even stripe count gives the two rendered colors `A₊,A₋`, their mean sets hue/chroma/luminance and their separation sets pattern contrast. Unresolved stripes integrate toward the mean in the CPU and viewer. Uniform illumination and an orthographic reference view provide a reproducible calibration. The Godot spatial shader below sketches the material evaluation in linear light. The `p,g,a` uniforms are already decoded gene values. The CPU uses the same stripe function sampled at its actual angular footprint.

~~~glsl
shader_type spatial;
uniform float p;
uniform float g;
uniform float a;

void fragment() {
    float phase = 6.0 * UV.y;
    float delta = a * min(p, 1.0 - p);
    // Integral of a periodic +1/-1 stripe over an interval, including minification.
    float halfwidth = max(0.00001, 0.5 * fwidth(phase));
    float lo = fract(phase - halfwidth);
    float hi = fract(phase + halfwidth);
    float stripe = (min(hi, 1.0 - hi) - min(lo, 1.0 - lo)) / (2.0 * halfwidth);
    float r = p + delta * stripe;
    ALBEDO = vec3(0.12 + 0.64 * r, 0.10 + 0.68 * g, 0.12 + 0.64 * (1.0 - r));
    ROUGHNESS = 1.0;
    SPECULAR = 0.0;
}
~~~

A 4,096-sample numerical quadrature checked the analytic stripe average over 195 subpixel positions and widths. The maximum absolute stripe error was 0.000555. Use identical diffuse illumination for sampled objects, plant and terrain. For sun, shade or fog, have both systems evaluate the same radiance transform before receptor projection. Present the player’s RGB through the normal display transfer once. Godot’s camera zoom may make a pattern visible to a player beyond an animal’s resolution. An optional inspector view can show the selected animal’s actual six ports. Matching gene values, rendered material values and pre-tonemap radiance is the falsifiable one-to-one mapping. Different physical appearances can then intentionally yield the same receptor response.

## Sixty-second falsification and reproduction

The standalone C++20 timing replay advances **3,600 ticks**, 500 moving bodies and 32 rays per eye, or **57.6 million ray exposures** per worker configuration. It rebuilds a 64×64 optical grid, samples up to 12 cells per ray, resolves front surfaces, attenuates coverage with distance, updates image history, generates detector noise, quantizes and pools the six ports, and evaluates both motor outputs. One worker took **0.97–1.05 ms/tick** and four took **0.37–0.42 ms/tick** in two recorded runs, including synchronization. Both produced digest `13987762873630253944`. The 60 Hz budget is 16.67 ms per full game tick. The measured values cover this moving raster, optical transduction and compact controller. EnTT scheduling, the rest of the ecosystem and Godot frame time need measurement in the integrated product.

A second native check exercises 4,096 noise realizations of the explicit static metamer and 4,096 reflected fields with one through nine rays, including center rays, nonuniform taps, past-pixel changes and both motor outputs. A repeated 900-round ecology run produced identical censuses and authoritative-state digest `17551254383953548349`. The suite checks energy after each individual round. Determinism was measured on this Linux compiler and machine.

For engine integration, run the following acceptance microcosm for 60 simulated seconds at 60 Hz. Give a static blue animal and its ground patch equal green, then move both through an occluder and onto the other habitat. Render the same material on an inert body, a plant and a defended body. Exchange their debug IDs, stored energy and diets while holding geometry and light fixed. The complete rays and motor commands must match through every substitution. For the explicit solid-blue/ground pair the red-only observer must produce zeros at full cover and the blue-only observer must fire on every unobscured full-coverage exposure. Repeat with mirror-reflected geometry, heading, UV orientation, previous image and RNG orbit. Every left/right port must exchange bit-for-bit, and the center ray must enter both pools. Compare one versus four workers with the same build. To quantify the integration budget at 500 bodies, record the complete tick and optical-system timings separately. Capture calibrated Godot swatches at near and far distances and compare pre-tonemap linear pixels to CPU radiance within one output quantization bin. This last engine/viewer comparison is a proposed product acceptance test.

Run from the project root on Linux with Python 3, NumPy and a C++20 compiler.

~~~sh
python3 -B analysis/raw_optics/optics_evolution_poc.py
python3 -B analysis/raw_optics/optics_evolution_poc.py --trace coupled --seed 149 --rounds 900
python3 -B analysis/raw_optics/optics_theory.py
~~~

The first command runs 60 matched population experiments, a deterministic replay, the optical checks, adversarial search and both native timing runs. A complete default run took **9.69 seconds**. A separate run with figure generation took 8.86 seconds. The executable lives in a Linux memory file and uses an independent compiler invocation. Add `--figure` to regenerate the plotted seed observations with Matplotlib. [Experiment runner](/home/karolito/evolution/analysis/raw_optics/optics_evolution_poc.py) · [Numerical adversary](/home/karolito/evolution/analysis/raw_optics/optics_theory.py) · [Native arena and optical kernel](/home/karolito/evolution/analysis/raw_optics/optics_arena.cpp)
