# FloraBiomesV2 · living tissue, water and canopy light

**The wet–dry cover response replicated. Reciprocal invasion failed.** Across six held-out landscapes, mean left-minus-right cover was **+0.685767** with rain on the left, **−0.657842** with rain on the right and **+0.017929** under equal rain. The periodic life-table experiment gave rare-lineage multipliers **1.036507069** and **0.969751946**. One lineage could replace the other in that closure. Persistent coexistence of specialist biomes remains an open empirical question.

A shared integer ledger sustained grazing, death, dispersal and decomposition with **zero C, N, water, energy and Si residuals**. The end states at 1, 4 and 8 workers matched byte for byte. The strongest theorem here concerns a plant with a fixed funded tissue budget, expressed in four simultaneous assays. It applies to every allocation in the specified recipe cone. Population persistence, animal behavior, unmodelled chemistry and a running Godot renderer sit outside that theorem.

Run from the repository root on Linux with Python, NumPy, SciPy/HiGHS, GCC C++20 and OpenMP. The driver rebuilds the standalone executable inside this directory. One measured run including compilation took **3.614 s**. Timings vary with system load.

```sh
python3 -B analysis/flora_biomes_v2/flora_poc.py
```

[Reproduction and certificates](/home/karolito/evolution/analysis/flora_biomes_v2/flora_poc.py) · [Tissue, physics and POD](/home/karolito/evolution/analysis/flora_biomes_v2/flora_v2.h) · [C++ arena and adversarial fixtures](/home/karolito/evolution/analysis/flora_biomes_v2/flora_arena.cpp)

## 1. Integer ledger, Petri invariants and Gordan alternative

Let a lot of each organ carry the following indivisible inventory. Units of elemental quanta and energy are sandbox units. The material-to-geometry constants below fix the conversion to metres. Intrinsic radiant and chemical energy, including terminal heat, make up the energy ledger. Water is isothermal. Gravitational/latent energy and environmental work extraction would require additional physical accounts before coupling to a mechanical or thermal engine.

| Lot | C | N | Water | Energy | Si |
|---|---:|---:|---:|---:|---:|
| Basal or apical leaf, root, wood, fruit, seed | 4 | 1 | 1 | 4 | 0 |
| Mineralized thorn | 4 | 1 | 1 | 4 | 1 |
| Toxin tissue | 4 | 3 | 1 | 4 | 0 |
| Mineral-associated humus | 1 | 0 | 0 | 1 | 0 |

Each fixation consumes 4 atmospheric C, the organ's N and Si, 3 topsoil water and 5 absorbed radiant energy. It produces one organ lot, 2 atmospheric water and 1 heat. Respiration returns the whole lot to atmospheric C, mineral N/Si, topsoil water and heat. Decomposition returns 3 C to air, 1 C to humus, all N/Si to minerals, 1 water to soil, 3 heat and 1 energy to humus. Humus oxidation transfers its remaining C and energy to air and heat. This minimal MEMS-inspired pool has no bound N. Each seed packet owns eight funded seed lots. Germination allocates four to basal buds and four to roots.

Write the commit as $x'=x+Bq+S\xi$. The header supplies the compiled tissue recipe vectors to the auditor. $L$ is the five-row composition matrix. $B$ has same-composition transport and organ relabellings, including root resprouting, germination, gut, snag, log, litter and carcass ownership. $S$ has photon fates, fixation and oxidation. Integer arithmetic verifies $LB=LS=0$ on **51 places, 36 transport columns and 30 reaction columns**. Spatial copies of places just repeat their columns of $L$. Capped integer extents and immediate donor debits preserve nonnegativity. When multiple outgoing edges over-request a donor, the runoff commit first apportions its stock. Incoming material becomes available to the following phase.

The Gordan LP permits arbitrary signed neutral transport $u$ and searches for $Sv+Bu=0, v\ge0, \mathbf1^Tv=1$. HiGHS reports infeasibility. An independently checked **integer separator** gives potential −1 to incident sunlight, +1 to reflected light, transmitted light and heat, and zero to every other place. Its product with $B$ is zero and its minimum product with any $S$ column is **+1**. Multiplying a putative zero-cycle by this vector gives at least one. Reversing its sign gives the strict downhill convention. Conservation alone cannot establish this result. Allowing a reverse respiration recipe that consumes heat makes the cycle LP feasible, and omitting the fixation heat produces an exact −1 energy residual. Pure water circulation or carriage has zero reaction extent and is admitted by this audit.

A mutant changes nonnegative combinations and rates of funded organ recipes. Therefore any nonzero metabolic combination keeps the strict sign. A new biochemical column requires recomputing both products and the alternative. The law supplies no heat-to-work reaction. A proof over arbitrary future handwritten chemistry would be unsound.

## 2. One head law from trail to taproot

Each conducting edge proposes $q=\Delta t K(h_i-h_j)$. Constants below absorb the sandbox update duration. Elevation and water potential use the same relative head scale. The local surface, topsoil and deep heads are $z+W_s/400, z+W_t/C_t-1, z+W_d/400-1.15$. Humus raises $C_t=400+\min(400,2H)$. Infiltration uses $145(1-s)^2[1+R/(20+R)]$, where $s\in[0,1]$ is continuous compaction and $R$ is funded root biomass. Positive infiltration is capped by surface water and remaining topsoil capacity. Matrix exchange uses conductance 3.

For surface runoff, fit the water-surface plane on every adjacent triangular facet. Compare its constrained downslope gradient with boundary edge slopes. Route on the steepest facet, splitting by the angle between its bounding directions. Each proposal uses $K=180w_e/d_e$, positive head drop and distance $d_e$. Donor-limited shares are rounded jointly. Edges beyond the finite grid are closed. Wetting on a concave patch can change the next routing direction. [Tarboton, D∞ routing](https://doi.org/10.1029/96WR03137)

A massless xylem junction connects topsoil and deep water with $K_t=2R, K_d=R$. At atmospheric draw $D$, its head is $(K_t h_t+K_d h_d-D)/(K_t+K_d)$. The signed top and deep withdrawals sum exactly to $D$. Joint clipping keeps both donors solvent. With $D=0$, the remaining flow is $K_tK_d(h_d-h_t)/(K_t+K_d)$. This small network stands for an established deep connection. The contract supports severing the deep route. Root depth in the POD is an expressed length, while the sandbox treats the deeper connected reservoir as a lumped compartment. [Richards and Caldwell, nocturnal hydraulic lift](https://doi.org/10.1007/BF00379405)

| Paired fixture | Control | Intervention | Measured consequence |
|---|---:|---:|---|
| East-facing slope, trail infiltration | 120 | 0 | First east cell reached 123 vs 3 water. Net plant growth was 11 vs 1 lots |
| Slope rotated 90°, same trail cell | 120 | 0 | The same water and biomass gain moved to the north cell |
| Oblique slope | All 120 infiltrated | 77 east, 43 northeast | First east cell reached 80 water and gained 11 lots |
| Taproot disconnected at dusk vs connected | 20 morning water, 6 new seedling lots | 31 morning water, 10 new lots | Daytime top withdrawal was 4. Nighttime release to topsoil was 11 |

The slope fixture starts with identical paid plants and soil across all 49 cells. Only the source compaction changes, from 0 to 0.94. The cardinal cases deliberately use a single pulse large enough for an easily resolved difference. The dusk treatment has identical pre-night history, light and paid root mass in both arms. The seedling receives the same light budget in the morning.

## 3. A crown closes gaps, uses light and exposes radiance

Two bud strata hold independent leaf stocks. Each leaf lot carries four C quanta and expresses 0.035 m² of leaf. Total area is $A=C_{leaf}/\mathrm{LMA}_C$ with $\mathrm{LMA}_C=4/0.035$. Leaf layers and fruit surfaces are sorted by descending height with a stable seat/bud tie break. Each contributes $8(1-\exp[-A/1\,\mathrm{m}^2])$ strip widths in a one-square-metre patch. Eight strips fill from the highest layer downward. $Z^*$ is the layer height at cumulative width eight. Sparse cells retain $Z^*=0$. Overtopped layers receive transmitted flux. This is a discretized perfect-plasticity canopy closure with fractional boundary strips.

For each linear band $b$, $A_b=1-R_b-T_b$. For leaves $R=(.08,.18,.06), T=(.12,.22,.09)$. Fruit uses $R=(.73,.12,.035), T=(.012,.012,.012)$. Covered integer flux is partitioned once into reflection, transmission and the absorption remainder. A reverse escape factor through foreground layers determines how much reflected energy leaves the canopy. Blocked return radiation becomes heat. Photons reaching soil see $R_s=(.34,.23,.13)-H/(20+H)(.27,.18,.095)$. The porous lower boundary transmits one twentieth of the unreflected whole-quanta ground flux. The arena books upward output per strip and band, exported light, heat and the photosynthetically available absorbed budget. A diagnostic unit-illumination pass updates potential irradiance for growth direction. It never credits energy.

The side-view oracle composes material samples front to back in linear space with $P'=P+T P_b, T'=T T_b$. A background contributes $P+TB$. It resolves the same paid stem dimensions, tip span, fruit count and bud areas at **128×128** samples. Mid LOD stores quantized 4×4 cell averages. Far LOD composes depth layers first and then stores 16×16 cell averages. Both store three foreground and three transmittance channels at 16-bit precision. Each comparison integrates the same angular footprint. Rendering the same pixel domain preserves occluder/fruit covariance. A separately averaged foreground and background card failed by **0.0543867** on white.

| Max absolute channel error vs near | Mid, black | Mid, white | Far, black | Far, white |
|---|---:|---:|---:|---:|
| Intact plant | 0.000004585 | 0.000004151 | 0.000007552 | 0.000013996 |
| After complete low browsing | 0.000004585 | 0.000003817 | 0.000007618 | 0.000014156 |

The allowed error is **0.00392157**. The intact fixture sampled 20 fully occluded fruit pixels, 24 exposed fruit pixels and 378 open browse-gap pixels. Removing the occluded fruit changed its pixels by exactly zero. Visible fruit changed one linear channel by up to 0.73. For a fixed eye the largest change through three 30-tick rebuilds, including the dual POD copies, was **0**. A real removal of basal leaves changed the stationary eye by **0.12**. The oracle exercises the linear radiance input to RawOptics. Detector sampling noise, Godot shaders, frame pacing, arbitrary viewpoints and live animal behavior require product integration tests.

## 4. Paid wood, projected light steering and the generalist attack

With circular Poiseuille conductance proportional to $A^2/\ell$, the sum of tissue maintenance and pumping cost is $J=\ell(aA+bq^2/A^2)$. For $a,b>0, q\ne0$, the stationary point satisfies $A^3=2bq^2/a$, and $J''=6\ell bq^2/A^4>0$. A dormant unfunded segment carries zero flux. At the optimum, total cost and wood volume per unit length both scale as $|q|^{2/3}$. A common segment carrying two equal flows costs a fraction $2^{-1/3}$ of two separate segments. **20.6299474016%** of their shared-length cost pays for extra twig length. This percentage follows from the exponent. The conductance and tissue-volume units remain calibratable physical constants.

The arena places two tips at lateral offsets $\pm s\ell$ and height $1.5\ell$. A shared unit trunk has dimensionless volume cost $2^{2/3}+2\sqrt{.25+s^2}$. Two independent straight stems rooted below their tips cost 3. Equality occurs at $s=0.498857642013$. At $s\pm10^{-6}$, the builder chose a common root point and two roots separated by **1.23053169 m**, respectively. The realized length scales with available wood volume, 0.00015 m³ per lot. One tip needs $0.003 q^{2/3}$ m² and has design flow $q=.25+3(g_{low}+g_{high})$. Both tips together can deliver $36q$ water quanta per update, further limited by available water, funded root uptake, nitrogen, Si and light. The arena compares two funded two-tip networks. Unrestricted graph topology evolution and continuous wood remodelling are beyond this experiment.

A newly paid extension updates the unit tangent by normalizing $t+0.03\,\Delta n_{wood}(I-tt^T)\nabla I$. The lateral derivatives use the preceding published canopy transmission field. The vertical component uses the difference between open-sky and local irradiance. For every orthogonal map $U$, the projector transforms as $U(I-tt^T)U^T$. The measured mirrored lean was **+0.281758666 and −0.281758666 m** with equal second lateral component. The two-tip steady-flow check also compared a seven-node asymmetric Laplacian to its Schur complement $K_{bb}-K_{bi}K_{ii}^{-1}K_{ib}$. Independent full-system Dirichlet solves across all boundary basis vectors and signed/constant heads gave maximum flux error **4.44×10⁻¹⁶**. Elimination requires an interior path to a retained boundary. Transient stored water needs its own state.

**Exactly solved stock challenge.** Each row specifies externally requested simultaneous services, in normalized organ-lot equivalents for a 100-lot plant. They are challenge loads, and the ecology update never reads these rows. Leaves may be shared across all demands. Either thorn or toxin lots satisfy the defense challenge, granting the generalist its preferred mixture.

| Assay | Leaf | Root | Seed | Wood | Defense | Fruit |
|---|---:|---:|---:|---:|---:|---:|
| Fast open-site recruitment | 45 | 15 | 40 | 0 | 0 | 0 |
| Dry browse resistance | 15 | 45 | 0 | 0 | 40 | 0 |
| Tall canopy | 30 | 10 | 0 | 60 | 0 | 0 |
| Shaded fruiting | 50 | 10 | 15 | 0 | 0 | 25 |

For common attainment $x$, each organ pool must exceed $x$ times its column maximum. Adding those six dual inequalities gives $100\ge260x$. A primal witness in low leaf, high leaf, root, wood, thorn, toxin, fruit, seed order is **(20, 30, 45, 60, 20, 20, 25, 40) / 260** of available biomass. It attains $x=5/13=0.3846153846$ in every binding constraint. Each row alone attains one. A continuous LP reproduces the bound, and 65,536 simplex attacks, including near-witness sampling, reached **0.3807707390**. The proof bounds realized inventories for a shared body budget at the instant of the challenge. Temporal plasticity, a larger body or different challenge loads pose different questions.

**Physically relaxed attack.** Permit Beer interception and optimally shared Poiseuille support to replace the linear leaf and wood requirements. At attainment $x$, photonic service in the apical bud stratum requires at least $l(x)=-\log[1-x(1-e^{-.035\times50})]/.035$ leaf lots. A fixed-head root-lift challenge scales linearly with roots. Root, seed, defense and fruit together still require $150x$ lots. Require both $x$ of design tip flow one and $x$ of the attainable height of 60 wood lots at that flow. Even a vertical, zero-spread optimal trunk needs $60x\max(.25,x)^{2/3}$ wood lots. The three summed lower costs strictly increase. At $x=0.46359842$ they exceed 100. A continuous aligned-genome witness takes $L=\max[l(x),100(x-.25)/3]$, $q=.25+3L/100$ and $W=60xq^{2/3}$. At **0.446043811** it exactly spends the budget and delivers the requested services. The resulting upper/lower gap is **0.017554609**. These are scale-normalized continuum assays. Small integer plants incur organ and photon rounding.

## 5. Bites, funded seeds and nurse logs

A mouth supplies reach, lot demand and a detox-N budget. Basal and apical bud heights are $0.22h$ and $h$. The commit filters each bud by reach, applies thorn handling and toxin intake limits, then transfers each accepted lot to the mouth. Prefix apportionment retains fractional composition across bite boundaries so repeated small requests cannot round away the attached defense. A fixture compares a single eight-lot bite to eight one-lot bites. Both carry the same toxin. Two serial ground-level claimants and a third retry obtained **7, 3, 0** basal lots, exactly **0** of the 30 apical lots, and raised the accessible foliage floor to **2.143197298 m**. Biomass assimilation and detox downstream of the mouth belong to the animal.

Dead wood enters a standing snag. Keyed integer rounding of $n(1-e^{-k\Delta t})$ transfers snag to fallen log, log to decomposed wood and humus to mineralized carbon, at rates .15, .075 and .025 per coarse update. Litter and carcasses decompose at .10 and .15. The continuous exponential law composes exactly across time steps. Stochastic rounding is deterministic for a fixed event key and unbiased over keys. Different step partitions need not realize the same integer trajectory.

The N-limited two-cell contrast relocates the same 48-lot fallen log to the remote cell in the removal arm. Over 20 updates the local seedling acquired **1 N** without the log and **40 N** with it. **39** of the 40 were first-passage wood tracer. Cumulative release was **39**, and **30** humus lots remained. The mineral tracer starts at zero, is introduced solely by log decomposition and is retired on first uptake. At every update $N_{released}=N_{available,tagged}+N_{acquired,tagged}$. The measurement tracks provenance through first acquisition.

An eight-lot mature packet moves either to a nearby seedbed or into a carrier with one paid fruit lot. The arena uses a short synthetic carrier path biased toward adjacent cells with higher compaction. It retains the genome, lot count, release round and location. An unestablished packet remains in the seed bank for eight rounds, then funds litter. The hidden-reserve fixture starts both patches at cover **0.034394584**, equal topsoil water and equal total atoms. One owns buried roots and a viable packet, the control has the same material as litter. After identical rain, covers were **0.099675474 vs 0.034394584**. This joint intervention identifies aggregate biological memory. It does not identify separate effect sizes for roots and seeds.

## 6. Landscape forcing, rare invasion and throughput

Seed **37** was used during implementation. An initial development series used 6001–6006. After adding the stem delivery limit and finalizing the optical/feeding paths, **7901–7906** were held out for the final law. Each final seed starts 145 founders in a 16×10 patch grid. Positive organ targets are independently drawn and normalized. Children multiply each parental share by $\exp[.38(2u-1)]$, renormalize, and inherit a perturbed lateral spread. There are two establishment seats per cell. Resource availability, paid offspring, establishment, browsing, maintenance and mortality determine descendants. Labels such as grass, shrub and giant have no runtime representation.

The only wet-side branch supplies rain of 40–59 vs 2–4 quanta per update. The reversed arm swaps only the water boundary. Equal rain supplies their per-cell integer midpoint. Nonlinear response to mean rain can change total cover. The observable is mean canopy closure across rounds 61–72, with one vote per cell and round. Signed differences below use the same left-minus-right orientation in every column.

| Seed | Wet left | Wet right | Equal rain | Births, wet-left arm | Max descendant generation, wet-left arm |
|---:|---:|---:|---:|---:|---:|
| 7901 | +0.740859 | −0.641351 | +0.044663 | 276 | 4 |
| 7902 | +0.693467 | −0.688671 | +0.027052 | 260 | 3 |
| 7903 | +0.695592 | −0.633798 | +0.028536 | 285 | 3 |
| 7904 | +0.643594 | −0.675608 | −0.025077 | 286 | 3 |
| 7905 | +0.693522 | −0.654829 | +0.006006 | 286 | 3 |
| 7906 | +0.647568 | −0.652796 | +0.026396 | 278 | 4 |

Every recorded offspring inherited a changed allocation. Cover divergence establishes a water-forced vegetation mosaic. Endpoint mean wood/seed allocation varies among seeds and controls. These short runs do not establish four stable species, unforced spatial patterning or long-run adaptive divergence.

For the periodic challenge, two continuously sampled calibration genotypes (keys 37 and 38) each undergo 96 single-cell replicates per season with 140 funded initial lots, empty mature-seed stores, variable initial water and six seasonal updates. Measure adult survival $d$, seedbed moisture acceptance $m$ and new whole eight-lot seed equivalents $f$. Wet/dry receipts $(d,m,f)$ were $(.916667,.5,.614583)$/$(.916667,.375,.145833)$ for lineage 0 and $(.916667,.4375,.5)$/$(.916667,.375,.135417)$ for lineage 1. The two-stage projection uses $g=m e^{-A_{resident}}$ for Poisson free space and $M=\bigl(\begin{smallmatrix}.5(1-g)&f\\g&d\end{smallmatrix}\bigr)$. The .5 bank carryover and adult-stage standardization are explicit closure assumptions. The reported Floquet multiplier describes invasion in that periodic projection.

Resident 0 converged to adult densities **1.24305852 / 1.23211635** at wet/dry onset. Resident 1 converged to **0.98488243 / 0.97106265**. Each resident's own seasonal product has spectral radius one to $10^{-10}$. The alternative lineage's multiplier is the Perron root of $M_{dry}M_{wet}$ on the corresponding resident orbit. Lineage 0 invades resident 1 at **1.036507069**. Lineage 1 declines in resident 0 at **0.969751946**. Periodic water alone did not protect the less productive lineage in this assay.

**Linux GCC 13.4, C++20, −O2, OpenMP, 160×160 cells.** The exact-start workload averages four updates initialized with 5,000 live plants each. The evolving replay runs 12 uninterrupted updates from 5,000 to 10,161 live plants. Both include runoff, growth, optics refresh, death and dispersal. The timer encloses the update kernel. Initialization, invariant scans, canonical serialization, Python comparisons and compilation are included in the whole-command wall clock. The cadence is one update per 30 simulation ticks. An amortized tick number describes throughput, while the update column measures the synchronous frame burden.

| Workers | Exactly 5,000 at start, ms/update | ms/60 Hz tick | Evolving replay, ms/update | ms/60 Hz tick |
|---:|---:|---:|---:|---:|
| 1 | 17.088162 | 0.569605 | 19.122217 | 0.637407 |
| 4 | 4.943723 | 0.164791 | 5.728654 | 0.190955 |
| 8 | 4.174784 | 0.139159 | 4.491537 | 0.149718 |

The evolving replay recorded 30,069 leaf lots bitten, 2,959 snag lots fallen, 1,800,923 runoff quanta routed, 76,544 log lots decomposed, 2,509 gut packets and 6,011 births. Every coarse update checked all five element totals, individual nonnegative stores and tracer balance. The driver compares all **12,272,912 canonical bytes** across worker configurations. SHA-256 was **`286fa29fc07b365d814617fc8af0787fe6e5d6f89503dfcfb83fb91c6b894dd2`**. The comparison concerns this Linux binary across schedules. Cross-compiler floating-point lockstep would require its own validation.

## Product replacement contract and Architecture A

`flora_v2.h` is a freestanding C++20 reference. `Plant` owns live integer tissue, the inherited allocation, tangent and bite-composition cursor. `Cell` owns water, mineral, atmospheric, optical, detrital and thermal accounts. `Packet` owns viable seed material. The sandbox `World` demonstrates the executor and test boundaries. Adoption requires adapters at the existing ECS and snapshot boundaries. [Header and compiled POD assertions](/home/karolito/evolution/analysis/flora_biomes_v2/flora_v2.h:71)

| Call or boundary | Ownership, order and result |
|---|---|
| `head_flux`, `infiltration`, `root_exchange`, surface proposals | Sample `CompactionGrid::compaction(ix,iz)` at its completed tick. Align world-to-cell transform and explicit boundary conditions. Collect plant root shares once per cell. Compute from frozen heads, cap by donor and commit downstream credits in stable source/edge order. [Compaction API](/home/karolito/evolution/sim/include/evolution/sim/environment/compaction_grid.h) |
| `illuminate`, `fix`, `steer`, `express` | Replace template growth, seeding and cleanup writers with the sole funded store owner. Maintain plant-frame spatial lookups and stable IDs. Use paid low-/high-bud slots and root/wood reserves. Coarse physiology reads the last committed light field. Publish a new optical field after commits. [Current systems](/home/karolito/evolution/sim/include/evolution/sim/environment/plant_systems.h) · [Plant frame table](/home/karolito/evolution/sim/include/evolution/sim/hot/plant_frame_table.h) |
| `bite(Plant&, Lots& mouth, double reach, Q demand, Q detox_n)` | At the contact tick, the BiomechanicsV2 mouth supplies world-relative reach, cutting throughput and detox headroom. Order colliding claims by tick, plant ID, claimant stable ID and contact ordinal. Commit against live buds and return the actual packet composition. Feed the same stem capsules to collision. Compare body width to the usable two-stem corridor, then test the actual path near branch junctions. The single-trunk zero-clearance sentinel identifies the absence of an internal passage. [Feeding claims](/home/karolito/evolution/sim/include/evolution/sim/hot/feeding_claims.h) · [Body widths and jaw](/home/karolito/evolution/analysis/biomechanics_v2/biomechanics_v2.h) |
| Fruit, `GutSeedComponent`, death | Version gut packets to carry lot provenance and four conserved amounts, or a recipe ID and lot count. Reserve a real carrier slot before detaching a packet. A full four-slot gut leaves the seed on the plant or drops it to a funded seedbed. On release, use the carrier's committed transform. On carrier death, move outstanding holdings to named carcass/soil pools. Replace the existing off-ledger ingestion and external-N germination adjustment. [Existing gut packet](/home/karolito/evolution/sim/include/evolution/sim/components/plant.h:76) · [Existing dispersal](/home/karolito/evolution/sim/src/environment/plant_systems.cpp:796) |
| RawOpticsV1 | Sample the visible linear-RGB field with the eye's footprint, background and occlusion. Populate center, surround and previous center in `OpticalFootprintV1`. Use the existing receptor projection and noise downstream. Use last observed eye radiance for temporal differences. A coarse refresh itself has zero motion. Keep geometry IDs and toxin state in physical/debug interfaces. [Optical footprint](/home/karolito/evolution/analysis/raw_optics/findings.md:166) |
| `PlantRenderInstance` → GDExtension | Append the versioned POD to the plant snapshot, copy on committed revisions, update both snapshot and delta hashes. The existing packer emits 16 floats per instance including species ID. Architecture A keeps the transform/instance stream and adds dual trait texture snapshots plus stable-ID-to-row mapping. The GDExtension consumes snapshots only. [Snapshot](/home/karolito/evolution/sim/include/evolution/sim_api/sim_snapshot.h:152) · [Current Godot packer](/home/karolito/evolution/game/native/evolution_sim/src/evolution_sim_node.cpp:251) |

`PlantMorphology` is trivial, standard layout, 96 bytes, containing 24 IEEE binary32 values. `trait_texels()` bit-casts the compiled object to six RGBA texels. Offsets increase by four bytes per component. Width is six texels, height is the active row capacity. Stable ID, revision, tile page and world transform reside outside the float POD. A height exceeding GPU texture limits starts another page.

| Texel | R | G | B | A |
|---:|---|---|---|---|
| 0 | height m | crown radius m | lowest occupied bud height m | lower leaf area m² |
| 1 | upper leaf area m² | lean x m | lean z m | branch junction height m |
| 2 | basal stem radius m | stem center spacing m | inner clearance m | tip span m |
| 3 | fruit radius m | fruit attachment height m | thorn lots / leaf lot | toxin N quanta |
| 4 | leaf reflectance R | leaf reflectance G | leaf reflectance B | leaf transmittance R |
| 5 | leaf transmittance G | leaf transmittance B | expressed root depth m | funded fruit count |

Godot 4.4 stages previous and current trait pages as linear `Image::FORMAT_RGBAF` / RGBA32F. Fetch the six texels with integer coordinates, nearest filtering and mipmaps disabled. Double-buffer stable IDs as well as values. Initialize both copies on spawn, row reuse or restore. Interpolate continuous geometry by snapshot time. Switch counts and topology on the committed revision. A stationary scene reads identical float bits across the boundary. At 5,000 rows, two raw pages occupy 960,000 bytes.

Near field uses modular MultiMesh stem capsules, two bud strata, thorns and fruit sockets. Decode local position in the same tangent/world basis as the simulation, then use the stable row's material. Mid and far tiers build view-dependent premultiplied foreground plus three-band transmittance from the same geometry. Compose per covered sample before footprint filtering. Bake colored $P,T$ into paired linear textures. Rebuild the affected tiles on a bite, fruit change, topology change or ground radiance change. Interpolate the final $P,T$ of co-registered transitions to blend LOD. Ordinary one-alpha cards cannot represent independently transmitted RGB. The 24-float row describes this bounded two-tip grammar. A general botanical graph would require a versioned segment side buffer.

The production save needs rules version, closed ledger stocks, living organ lots, tissue targets, tangent, bite-prefix state, gut/soil packets, snag/log/humus, per-cell compaction timestamp, upcoming stable ID and scheduler phase. Restore optical history coherently or initialize previous=current. Legacy plants record energy and N with species-based expression. Carbon/water/Si opening balances require a declared import convention and explicit reconciliation. The payoff for removing the legacy off-ledger seed path depends on making that transfer atomic.

The sandbox traverses $O(N_{cells}+N_{plants}+N_{packets})$ per coarse update with fixed eight strips, eight directions, two plant seats and at most six solar layers per cell. Organ inventory, bite and POD expression cost constant time per individual. The reference keeps dead historical individuals for canonical replay and allocates growth for births. An engine port can recycle stable-ID-independent storage slots. The 60-second in-engine acceptance fixture is a stationary viewer and eye over the two-tip scene, repeated contact at 60 Hz, a 30-tick physiology cadence, dusk, one fallen log and swapped rain after 30 seconds. Compare debit ownership, eye radiance, near/mid/far foreground and transmitted light, four- and eight-worker state and first-passage wood N against the standalone fixtures. The checked deliverable is the prototype and integration contract. Live GDExtension/MSVC throughput and live Godot parity have yet to be measured.
