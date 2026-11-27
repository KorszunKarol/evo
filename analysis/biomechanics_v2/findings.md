# BiomechanicsV2

**Six fresh populations with abrasive browse retained both feeding guilds through 24 game hours and averaged 494.78 animals in the final six hours, against a resource-balance prediction of 500.** They ended at 615, 558, 498, 434, 388 and 573. Individual censuses across the experiment ranged from 127 to 738. The original-surface six-seed experiment also retained both guilds and ended at 499, 497, 573, 490, 459 and 442. All four physical assays resist a generalist. The best attainable fraction of all four specialist optima lies between **27.9322% and 27.9529%**. The closest pair, sprinter and stalker, tops out below **78.380%**.

**The four-specialist ecology hypothesis failed.** Descendants of identical founders developed different masses and tissue allocations. Hard-browse users were heavier than refuge users. The common-motor ablation reduced the prespecified habitat divergence statistic by **12.1%** in the primary cohort and **40.1%** in the clonal cohort. Both miss the 50% collapse criterion. Of 2,561 animals alive at six hours across the primary seeds, **zero** had a genome reaching 85% of even one laboratory specialist optimum when expressed as an adult. A separate six-seed test adding abrasive plant contact produced heavier, more heavily armored, slower browsers. Removing locomotor coupling reversed the average open-ground speed advantage. Four discrete ecological specialists remain undemonstrated. [Machine-readable results](/home/karolito/evolution/analysis/biomechanics_v2/results.json)

Run from the project root with `python3 -B analysis/biomechanics_v2/biomechanics_poc.py`. The recorded invocation, including compilation, optimization, ecology, benchmark, compression and plotting, took **18.38 s** on a Ryzen 7 7800X3D. The driver uses Python 3.10, NumPy, SciPy, Matplotlib and a C++20 compiler with OpenMP. Source files, compiler output, plotting cache and results live in this directory. [Driver](/home/karolito/evolution/analysis/biomechanics_v2/biomechanics_poc.py) · [Every census and terminal phenotype](/home/karolito/evolution/analysis/biomechanics_v2/observations.json.gz) · [Population figure](/home/karolito/evolution/analysis/biomechanics_v2/population.png)

## One funded body

The legacy audit found a 63.895 kg body at the 12 m/s ceiling, and found that three niches could share an imported 0.5 kg genome. The engine derives a speed cap from hip height, overrides adult storage with a lifecycle multiplier, and reads green and red coat latents in digestive efficiency and detox. Legacy feeding can credit the killer immediately. The V2 arena is a standalone replacement candidate. All coefficients below are effective game-material or habitat values. The conservation identities and size scaling come from the model. The numerical values are not measurements of real animal tissue. [Legacy adversarial audit](/home/karolito/evolution/analysis/ecology_viability/findings.md) · [Speed derivation](/home/karolito/evolution/sim/src/genetics/body_plan.cpp:296) · [Pigment and gut](/home/karolito/evolution/sim/src/genetics/phenotype_builder.cpp:235) · [Stage storage](/home/karolito/evolution/sim/src/genetics/phenotype_builder.cpp:601) · [Historical feeding and census definitions](/home/karolito/evolution/analysis/ecology_stability/findings.md)

Let \(M\) be funded soma in kg, \(M_t\) soma plus attached embryo, \(x=M^{1/3}\), and \(x_t=M_t^{1/3}\). Every developing body has one composition \((u,a,d,e,j,s)\) for locomotor muscle, shell, digestive tissue, eye/neural tissue, jaw and charge-bearing reserve. Largest-remainder allocation assigns exactly \(2^{36}\) tissue shares. A gram of soma therefore has an exact fractional-gram allocation, including at juvenile sizes. Reserve capacity is \(600\,000Ms\) J. The energy actually present is a separate stock. Bound chemical energy is 55 J/g of animal tissue and 80 J/g of vegetation. The limiting mineral is one fixed-composition nutrient equivalent per gram of biomass. Water, carbon and individual elements have no separate dynamics in this model.

An animal draws both assimilate and mineral from the same bite. Digestion retains 84% of chemical energy. Up to 80% of incoming grams can bind to tissue once the quarter-charge buffer is funded. Each bound gram costs 55 J. Remaining mineral returns to the patch and surplus energy becomes heat. Soma grows to its inherited target first. One embryo can then grow to 35% of parental target mass. Birth transfers the embryo and one quarter of the child's **own** reserve capacity atomically from the parent. Death moves soma, attached brood and actual charge into one local carcass. Founders draw matter from the initial soil stock, and their initial chemical energy appears in the opening balance. Pigment has no input to these equations. [Body and charge](/home/karolito/evolution/analysis/biomechanics_v2/biomechanics_v2.h) · [Growth, assimilation and reproduction](/home/karolito/evolution/analysis/biomechanics_v2/biomechanics_arena.cpp)

### A shared wrench

| Physical quantity | Law and units |
|---|---|
| Body envelope and yaw inertia | Length \(0.28x_t\) m, width \(0.12x_t\) m, \(I=M_t(0.28^2+0.12^2)x_t^2/20\) kg m² |
| Effective leg moment arm | \(b=0.12x/(1+2a)\) m |
| Ground force and mechanical power | \(F_*=\min(48ux^2,0.85gM_t)\) N, \(P_*=36uM\) W, \(g=9.81\) m/s² |
| Drag and holding cost | \(D=0.018x_t^2(1+2a)\) kg/m, translational drag \(D|v|v\), yaw drag \(Db^3|\omega|\omega\), holding speed \(c=0.25\) m/s |
| Basal chemical power | \(6M^{0.75}(1+e+0.4d)+3(M_t-M)\) W |
| Shell and jaw | Shell thickness \(t_s=0.012ax\) m, jaw line-load \(J=1000jx\) N/m, clear-material gape rate \(12jx^2\) g/s |
| Digestion and aperture | Gut rate \(12dM\) g/s split between plant and animal enzymes by one heritable fraction \(\phi\). Combined eye aperture \(0.0004ex^2\) m² |

Muscle power scales with active volume. Strength and throughput at the mouth scale with working cross section. Shell thickness scales with shell mass per unit area. The same shell both shortens the effective leg moment arm and increases drag. Turning the body and redirecting its velocity require different components of the same ground wrench. The conservative feasible set is \(\sqrt{F_f^2+F_l^2}+|\tau|/b\le F_*\). Two opposed foot tractions can supply yaw. Assigning traction to that couple reduces the amount available for translation.

At \(h=1/60\) s, rotate the requested planar force into world coordinates. Set \(n=\|F\|+|\tau|/b\), \(L=h[\max(0,F\cdot v)+\max(0,\tau\omega)+cn]\), and \(Q=h^2[\|F\|^2/M_t+\tau^2/I]/2\). Choose the largest \(\lambda\in[0,1]\) satisfying \(\lambda n\le F_*\) and \(\lambda L+\lambda^2Q\le\min(hP_*,0.25E_{\rm available})\). The positive power root uses \(2W/(L+\sqrt{L^2+4QW})\). Apply the impulse, then integrate quadratic drag by its positive rational decay. The chemical debit is the work divided by 0.25, rounded upward to µJ and bounded by available charge. Heat is the debit plus the decrease in quantized kinetic energy. The quadratic term prevents a free launch from rest. Negative work and collision losses go to heat. [60 Hz kernel](/home/karolito/evolution/analysis/biomechanics_v2/biomechanics_v2.h:129)

Straight terminal speed is the smaller of \(\sqrt{F_*/D}\) and the positive root \(D v^2(v+c)=P_*\). A 1 kg, 38%-muscle, 6%-shell runner gives **8.705 m/s** and **8.3385 m/s²**. The 60 Hz trajectory settles at **8.692 m/s**. A 64 kg, 9%-muscle, 57%-shell browser gives **6.873 m/s** and **1.080 m/s²**. Requesting full forward force plus full yaw from rest gives **0.500012** of the pure-forward first-tick velocity. Empty reserve gives **0 µJ** kinetic gain. The two speeds are physical results for these allocations. Growth can increase speed when the added mass is active muscle. [Executable fixtures](/home/karolito/evolution/analysis/biomechanics_v2/bench.inc)

### The allocation adversary

Each assay maximizes the common multiplier of its demands. Every contestant must also achieve a 0.5 m/s² launch, \(ex^2\ge0.04\), 0.5 g/s soft processing and 1,800 s funded basal endurance. These requirements prevent all-muscle bodies with empty storage from defining a reference. Each task uses the same soma, coat and permanent enzyme split. Demands refer to separate physical maneuvers or foods, so pure launch and pure yaw can be tested on different ticks. These assays run offline.

| Role | Simultaneous reference capabilities at multiplier one | Certified specialist multiplier | Witness soma |
|---|---|---:|---:|
| Open sprinter | 12 m/s sustainable straight speed with chemical charge for four seconds at that speed, 6 m/s² launch | 1.3897498–1.3897501 | 14.750 kg |
| Heavy armored browser | 19.2 mm shell and 20 g/s on 250 N/m browse | 1.8931390–1.8931968 | 85.000 kg |
| Short-intercept stalker | 125 rad/s² launch yaw, 600 N/m jaw line-load, \(ex^2=0.35\) optical collection, 3 g/s on 65 N/m animal material | 1.1403118–1.1409299 | 3.463 kg |
| Narrow-refuge dweller | Inverse-width ratio \(0.12/\mathrm{width}\), \(ex^2=0.30\), 30,000 s basal endurance and 1.8 g/s on 35 N/m shoots | 0.9820010–0.9820317 | 1.056 kg |

The search covers all simplex faces, enzyme fractions and somatic masses from **0.175 to 85 kg**, including juveniles. Extra brood carries neither teeth nor muscle. It impairs clearance and increases inertia, basal cost and drag. At fixed soma, force-limited and grip-limited acceleration and yaw are nonincreasing with ballast. Grip cannot set the continuous straight power ceiling over this domain. At zero brood the dimensionless ratio \(P_*/(D v_{\rm grip}^3)\le0.201\sqrt{3/x}<0.47\), and adding ballast decreases that ratio. Thus adding an embryo cannot improve an assay vector.

For material resistance \(Y\), the oral rate is the smaller of the allocated gut throughput and \(12jx^2[1-Y/J]_+\). Requiring rate \(q>0\) implies \(j\ge Y/(1000x)+q/(12x^2)\). Plant and meat processing imply \(d\ge(q_P+q_C)/(12M)\), and the constructive split is \(q_P/(q_P+q_C)\). Width bounds \(x\) from above. Required shell, jaw, eye, muscle and reserve give lower bounds on tissue shares. In each of 3,500 adjacent log-size intervals, use the most favorable endpoint separately for each necessary inequality. Adding the share inequalities with unit multipliers gives a dual infeasibility certificate whenever their sum exceeds one. Grip and clearance can reject an interval independently. Bisection gives the upper bound. For the lower bound, construct an integer-gram body with dyadic shares, then evaluate its raw forward physics. Normalize constructive joint demands by specialist upper bounds and relaxing joint demands by specialist lower bounds. The reported intervals round outward. [Global optimizer and independent forward evaluator](/home/karolito/evolution/analysis/biomechanics_v2/certificate.py)

| Joint task | Certified fraction of respective true specialist optima |
|---|---:|
| Sprinter + browser | 56.5659–56.5823% |
| Sprinter + stalker | 78.3473–78.3792% |
| Sprinter + refuge | 71.3907–71.3954% |
| Browser + stalker | 28.7157–28.7374% |
| Browser + refuge | 40.9134–40.9163% |
| Stalker + refuge | 73.4380–73.4863% |
| All four | **27.9322–27.9529%** |

The best four-way witness weighs **26.429 kg**. It allocates 44.648% muscle, 28.405% shell, 3.636% gut, 1.257% eye/neural, 18.326% jaw and 3.728% reserve, with \(\phi=0.91710\). An independent forward attack sampled **131,072** broad and near-face allocations. Its best generalist reached **22.833%**. All 11 constructive witnesses passed the forward assays. A short analytic cross-check drops every cost except shell and clearance. A browser/refuge joint fraction \(z\) would require \(1.6T^*z\le ax\le x\le1/(R^*z)\), already giving \(z<0.580\). The tighter table includes the remaining tissues and functions. The interval argument is numerical with explicit slack. Changing the reference tasks or material coefficients changes the theorem.


## Sunlight, local mineral and serial carcasses

The toroidal 160 × 160 m landscape has 256 patches of 100 m². Each begins with 1,050 g photosynthetic biomass and 8,650 g mobile mineral before funding founders. The opening mineral inventory is **2,483,200 g**. A deterministic coordinate map supplies open flats, tough browse and 0.145 m fissures. Optical cover is 0.09, 0.55 and 0.74 respectively. Plant line resistances are 52, 230 and 38 N/m. A body can reach leaves in a fissure only when its current width fits, including brood. All founders and descendants use the same local movement, contact and feeding rules. Founders have continuous trait draws around one composition. Reproduction is clonal with heritable mutation of size, allocation and enzyme split. Ageing uses a Weibull wear time of shape three and scale 116 resource rounds. The game clock and tissue energy densities deliberately compress the life cycle.

In a 30 s round the incident energy is \(I_i=30\cdot100\cdot2.9(1-0.32c_i)\) J for patch cover \(c_i\). This is effective photosynthetically usable irradiance. Canopy interception is \(I_i(1-\exp[-0.00125B_i])\) with \(B_i\) in grams per patch. Fixation further multiplies by \(S_i/(S_i+900)\), with \(S_i\) local mobile mineral. Excitation carries the subgram remainder as stored µJ. Every 80 J fixes one gram when mineral is available. Transmitted light leaves the system. Heat includes absorbed energy that fails to fix tissue. Litter returns about 1.7% of standing plant mass per round. Living tissue below bite height forms a **220 g per patch phototrophic mat**, included in mineral stock, incident-light interception and tissue turnover. Replacement precedes senescence. Local soil gradients drive conservative exchanges with the four neighbors.

This protected producer surface matters. An early pilot with complete bare-ground grazing and no sustained basal photosynthetic area fell below 250 animals. The mat costs 56,320 g across the square and intercepts light by the same equation as leaves. It provides a mechanism for recovery of an overgrazed patch. The initial pilot also showed that giving every animal a full-speed search path while moving only 10 m between patches overestimated encounters. The final arena charges search energy, charges relocation and rotation, and subtracts their time from that round's feeding time.

A local encounter compares contact opportunity with usable oral throughput. All individuals can eat plants, carrion and accessible living tissue. A penetration event delivers only the portion of paid jaw work above target resistance \(65+50\,000t_s\) N/m. A wound stores cumulative fracture work. Lethality requires 19 J per kg of target, and repair consumes charge. A carcass retains shell resistance, remaining grams, chemical energy, position and identity. One mouth locks to one object, takes at most its service rate over the available time, and can lose the object to depletion or another local scavenger. A fresh kill gives the killer zero immediate intake in the serial arm. Each round decays \(\lceil g/13\rceil\) grams of each surviving carcass to local mineral and heat, even in an empty patch. Of **26,675,712 g** eaten from carcasses in six primary six-hour runs, **74.716%** went to someone other than the killer or came from natural deaths.

The long evolution runs coarse-grain movement into resting-to-resting flights, pivots and local patch encounters. Their commanded rates use body-specific force, inertia, drag, charge, optical aperture and oral processing. They do not integrate 60 mechanical ticks for every ecological second. The separate 60 Hz replay exercises moving, colliding and feeding bodies continuously. The coarse arena uses local material contact and an aperture-based search approximation. It contains no compiled AffinityBrain, RawOptics retina, wind solver or trail field. [Spatial arena](/home/karolito/evolution/analysis/biomechanics_v2/biomechanics_arena.cpp) · [60 Hz replay](/home/karolito/evolution/analysis/biomechanics_v2/bench.inc)

### Mass balance and the stability window

At every resource round, finite-arm mineral satisfies
\[
  \sum_i (S_i+B_i)+\sum_{\rm live}(m_{\rm soma}+m_{\rm brood})+\sum_{\rm dead}m_c=M_0.
\]
The energy check sums plant chemical energy, patch excitation, soma, brood, reserves, carcasses, accumulated heat and transmitted light, then subtracts opening energy and incident sunlight. The mechanical replay also includes linear and angular kinetic energy. Integer grams and µJ gave maximum residuals **0 g and 0 µJ**. The demand-fed arm additionally books every imported gram and its chemical energy.

A renewal calculation estimates headcount without an observed headcount in the formula. Let \(G\) be fixation minus litter, \(T\) the mean age at death, \(m_d\) the mean dead mass, \(\beta_P,\beta_C\) the measured fractions of ingested plant and carrion grams bound into animal tissue, and \(\rho\) the fraction of death mass reingested. Stationary animal mass gives \(D=\beta_PG+\beta_C\rho D\). Renewal gives \(N=TD/m_d\). Seed 71 supplied \(G=7,945.53\) g/round, \(T=62.265\) rounds, \(m_d=1,562.68\) g, \(\beta_P=0.75486,\ \beta_C=0.75959,\ \rho=0.64775\). These imply **470.45 animals**. This estimate depends on the realized mineral, light, turnover and eating conditions. The six primary seeds averaged 434.83 in hours 3–6 and 460.39 in hours 18–24. Six fresh replication seeds, 211–216, averaged 402.84 in hours 3–6.

For a two-guild local stability test, let \(H,C\) be consumer equivalents. Assign half of each mixed or unfed animal to each side. Use \(k(H)=aH/(1+ahH)\), \(\dot H=rH(1-H/K)-Ck(H)\), \(\dot C=(\epsilon k(H)-m)C\). The prey-only, finite-light diagnostic with animal feeding disabled gives \(K=672.844\) through ordinary births and deaths. It is a measured parameter of the reduction. The individual simulator has no \(K\) parameter. The pilot's own-kill mouth rounds per kill give \(h=4.49626\) rounds. Mean kills, consumer equivalents and death counts give \(a=9.18595\times10^{-5}\) per prey-equivalent per round, \(m=0.0168832\) per round, \(\epsilon=0.698878\) recruits per kill and \(r=0.0268950\) per round. The fit treats net diet transfers and scavenging as effective recruitment. Several of these coefficients use the pilot census.

The positive equilibrium has \(H_*=m/[a(\epsilon-mh)]\), \(C_*=rH_*(1-H_*/K)/k(H_*)\). Its determinant is \(\epsilon C_* k(H_*)k'(H_*)>0\). The sign of its trace is the sign of \(K-2H_*-1/(ah)\). Thus coexistence is locally asymptotically stable for
\[
 H_*<K<2H_*+1/(ah).
\]
Here **295.029 < 672.844 < 3,011.224**, \(C_*=184.438\), and \(N_*=479.467\). The Jacobian eigenvalues are **−0.00507629 ± 0.01419534i per round**. Two opposite 35% perturbations numerically returned to within \(3\times10^{-7}\) individuals of equilibrium after 3,600 rounds. The analytic stability proof applies to the reduced differential equations. The RM equilibrium reproduces the pilot mean by construction. In the actual spatial pilot, starting with 260, 380 and 560 individuals from the same total mineral inventory produced late means **436.64, 479.47 and 314.86**. This spread rules out a claim of unique convergence to 479 in six hours. [Renewal calculation and RM Jacobian](/home/karolito/evolution/analysis/biomechanics_v2/biomechanics_poc.py) · [Calibration data](/home/karolito/evolution/analysis/biomechanics_v2/observations.json.gz)

### Is there a dead nutrient pool?

The reduced Petri network has places for soil, edible plant, live soma, attached brood and carcass. Reactions include soil fixation by the funded basal mat, litter, feeding and growth, embryo synthesis, birth, parental death with brood and decay. Exhausting all **31 nonempty subsets** finds six siphons, each containing live soma. The sole inclusion-minimal siphon is **{live soma}**. Total animal extinction is absorbing. Realized feeding roles can disappear and later reappear among descendants.

A siphon concerns an empty set that cannot refill. The recycling claim needs a separate reachability argument. Every nonzero carcass strictly loses mineral each round until it is consumed or empty. Brood leaves through birth or parental death. Living tissue turns over through death. Local soil can fuel positive fixation even at minimum standing mat, and older mat tissue can return to soil on replacement. The one-gram diffusion remainder is scheduled across rounds. Heat is an intended energy sink. The nutrient argument assumes positive sunlight and the initialized living mat. Removing all primary producers would introduce another biological extinction state. An executable fixture mineralized a **2,347 g** isolated carcass in **73 rounds** while primary production continued. [Enumeration](/home/karolito/evolution/analysis/biomechanics_v2/biomechanics_poc.py) · [Decay fixture](/home/karolito/evolution/analysis/biomechanics_v2/bench.inc)

## Six matched populations

The primary experiment starts with 380 funded founders. Census follows every 30 s resource round. A feeder is plant-dominant or animal-dominant when more than two-thirds of its recent ingested energy comes from that source. Actual intake is exponentially weighted over 12 rounds. The prespecified persistence interval begins at three hours. At its start all six primary worlds had already lost every founder. Animal-dominant includes scavengers. During hours 3–6, the six worlds recorded **9,662 kills** and **4,864 births to actual killers that were animal-dominant when they reproduced**. The ecology uses local intake, survival, wear and funded births. Role labels and performance assays only read the simulation. [Initial experiment and outcome criteria](/home/karolito/evolution/analysis/biomechanics_v2/predictions.md)

| Seed | Mean N, hours 3–6 | Range, hours 3–6 | N at 6 h | N at 24 h | Whole 24 h range | Lowest plant / animal-dominant, hours 3–24 |
|---|---:|---:|---:|---:|---:|---:|
| 101 | 491.68 | 420–564 | 529 | 499 | 299–645 | 206 / 82 |
| 102 | 413.35 | 386–438 | 393 | 497 | 264–497 | 129 / 42 |
| 103 | 545.54 | 499–583 | 499 | 573 | 254–627 | 104 / 50 |
| 104 | 457.11 | 424–485 | 458 | 490 | 188–514 | 85 / 24 |
| 105 | 375.65 | 340–411 | 396 | 459 | 305–591 | 161 / 62 |
| 106 | 325.65 | 280–422 | 286 | 442 | 230–496 | 93 / 38 |

The complete 24-hour series averaged **414.64** animals, and **88.06%** of censuses fell in 300–600. Each final lineage-depth maximum was 41–49 generations. All six retained both feeding guilds throughout hours 3–24. Observed extinction was **0/6** over that interval. With independent seed trajectories, the exact one-sided 95% upper bound on horizon-specific failure is **39.30%**. No runs were dropped. A quasi-stationary distribution or indefinite survival has not been established. The fresh six-hour replication gave late means **381.69, 422.99, 314.01, 333.90, 476.13 and 488.33**, with both guilds present in all six. [Per-round observations](/home/karolito/evolution/analysis/biomechanics_v2/observations.json.gz)

| Matched change | Mean N, hours 3–6 | All-seed late range | Mean animal-dominant count, hours 3–6 |
|---|---:|---:|---:|
| Funded motor and serial mouths | 434.83 | 280–583 | 116.11 |
| Transfer the entire carcass to the killer immediately | 206.09 | 128–361 | 43.62 |
| Reference motor of 38% muscle and zero shell stiffness/drag surcharge on every body | 464.29 | 254–605 | 132.43 |

The instant-transfer arm produced lower abundance and fewer animal-dominant feeders. Immediate claim permits an animal to monopolize a carcass and dissipate unstoreable energy. The legacy 2,463-carnivore overshoot was not reproduced by that change alone. The separate open-supply control replaces every harvested plant gram at the patch with an explicitly booked import. At the **matched two-hour endpoint**, it averaged **3,028.33** animals, range **1,711–4,180**, against **423.50** under finite supply. This arm ends at two hours and has no density stop. The first hour already separates the means, **512.33 versus 338.00**. [Ablation curves](/home/karolito/evolution/analysis/biomechanics_v2/population.png)

### What actually diverged

The statistic is weighted between-habitat variance in log genetic adult mass, muscle share and shell share. Each trait uses the same within-seed founder standard deviation across matched arms. Habitat membership comes from the animal's recent plant intake at open, hard or narrow sites. Animals with predominantly animal intake or negligible recent plant intake are excluded from this particular test. Permuting these labels 499 times gives a descriptive within-seed null. Common ancestry and spatial autocorrelation limit its interpretation.

| Mean among six-hour plant users | Open | Hard browse | Narrow refuge |
|---|---:|---:|---:|
| Genetic adult mass, kg | 1.813 | 2.226 | 1.512 |
| Muscle fraction | 0.171 | 0.156 | 0.171 |
| Shell fraction | 0.0810 | 0.0817 | 0.0804 |
| Jaw fraction | 0.337 | 0.360 | 0.331 |
| Realized body terminal speed, m/s | 6.424 | 6.442 | 6.309 |

Five of six primary habitat permutations had \(p<0.05\). Separation was **0.16277** in surviving founders after 12 rounds, **0.09922** at six hours, and **0.08722** under the common motor. This catches habitat sorting of preexisting size variation. From a **single identical 1.85 kg founder phenotype**, six independent 12-hour populations developed mean within-seed standard deviations **0.854 kg, 0.0556 muscle share and 0.0352 shell share**. Their hard-browse and refuge users averaged **2.634 and 2.084 kg**. Clonal habitat separation was **0.05374**, compared with **0.03220** under the common motor. The mechanical intervention changes selection on tissue, while jaw, intake, aperture and geometric clearance still exert selection in both arms. Shell fraction and speed show little separation in the primary cohort. The highest terminal genetic assay ratios across seeds were **65.24% sprinter, 11.54% browser, 60.58% stalker and 74.47% refuge**. The heavy tank occupies a feasible corner that this environment gave animals little reason to reach. [Terminal phenotypes, founders and clonal controls](/home/karolito/evolution/analysis/biomechanics_v2/observations.json.gz)


### Abrasive forage and the speed advantage

A fresh matched experiment used seeds 311–316 and a 12-hour horizon. It tested the missing reaction force at the mouth. A 0.6 mm chip at 1,000 kg/m³ exposes 1/600 m² per gram. Cutting that surface costs its line resistance times area. The animal pays that work at the existing jaw efficiency. The same shell penetration law transfers a fraction of the work into wounds. At 230 N/m a 3.3 mm shell stops penetration. On the 38 and 52 N/m plants the skin alone suffices. The comparison changes one material interaction. It adds no role, survival bonus or targeted gene mutation. [Follow-up prediction](/home/karolito/evolution/analysis/biomechanics_v2/predictions.md)

| Twelve-hour cohort means | Open | Hard browse | Narrow refuge |
|---|---:|---:|---:|
| Adult kg with abrasive contact | 1.154 | 2.888 | 0.949 |
| Shell share with abrasive contact | 0.0963 | 0.1553 | 0.0867 |
| Muscle share with abrasive contact | 0.2211 | 0.1225 | 0.2269 |
| Speed with abrasive contact, m/s | 6.506 | 5.827 | 6.498 |
| Speed with abrasive contact and common motor, m/s | 8.563 | 9.387 | 8.481 |

Five of six seeds showed both heavier shell allocation on hard browse and greater speed on open forage. All six common-motor seeds had faster hard-browse users. Thus the average open-minus-browser speed changed from **+0.679 to −0.824 m/s**. Habitat separation in the three inherited traits rose from **0.24320** with the original plant surface to **0.45100** with abrasive contact. It fell to **0.37923** under the common motor, a **15.9%** decrease. Size and shell selection persisted after the locomotor speed advantage reversed.

Abrasive-contact populations averaged **494.57 animals** over hours 6–12 and had **3,595** deaths on material contact across the six runs. The 12-hour endpoints were **319, 591, 519, 717, 746 and 549**. All six maintained both trophic guilds throughout the measured interval, with minima of **133 plant-dominant and 29 animal-dominant** feeders. This conditional result costs an extra physical habitat parameter and has a wider endpoint range than the primary test. [All three contact arms](/home/karolito/evolution/analysis/biomechanics_v2/results.json)

### Predicted irradiance change on six unused seeds

Following the brighter abrasive runs to 24 hours exposed enrichment. Both guilds persisted, but hours 18–24 averaged **651.43** animals and individual counts reached **816**. On this material the early seed-71 renewal estimate was **352.45** and the local RM equilibrium **364.46**, with **263.40 < K = 410.03 < 3,002.04**. The model describes the operating point at which the rates were measured. Its fixed traits and turnover miss the subsequent shift.

Across those six runs, net primary production was 48.917% of gross. Holding canopy, litter and turnover fixed, the renewal law predicts the light required for a late mean of 500 as **2.9 × [1 + 0.48917 × (500/651.43 − 1)] = 2.57024 W/m²**. We tested **2.57 W/m²** on seeds 501–506, each with its own matched common-motor control. The simulation reads irradiance per square metre. It never reads the target count.

| Seed | Mean N, hours 18–24 | N at 24 h | Whole 24 h range |
|---|---:|---:|---:|
| 501 | 655.72 | 615 | 132–713 |
| 502 | 540.07 | 558 | 127–604 |
| 503 | 510.07 | 498 | 240–607 |
| 504 | 329.87 | 434 | 178–450 |
| 505 | 331.00 | 388 | 171–430 |
| 506 | 601.96 | 573 | 208–738 |

The independently predicted late mean was 500. The six-seed result was **494.78**, a **1.04%** difference. All six retained both trophic guilds from hour 3 to hour 24. The smallest counts were 90 plant-dominant and 14 animal-dominant feeders. Across the full 24 hours the average was **423.05**, and **52.60%** of round censuses fell in 300–600. Three-hour-to-six-hour mean N was 354.34. For this light level the early seed-71 RM estimate was **290.15** with eigenvalues **−0.003891 ± 0.007866i** and **215.12 < K = 388.24 < 2,101.63**. These early coefficients again underpredict the later evolving census. Finite light and a stable local reduction establish neither a uniform 300–600 band nor a single equilibrium for all phenotypes.

At 24 hours the open, hard-browse and refuge groups had genetic adult masses **0.952, 2.836 and 0.787 kg**, shell shares **7.13%, 15.11% and 6.87%**, and realized terminal speeds **7.004, 5.890 and 7.051 m/s**. The open-ground speed advantage was positive in **6/6** seeds. In the common-motor controls it was negative in **6/6**, with open and hard-browse means of **8.401 and 9.386 m/s**. The inherited-trait separation fell from **0.70508 to 0.52459**, a **25.6%** decrease. Across all **3,066** endpoint animals, zero crossed the 85% mark for any laboratory specialist. This experiment achieves multi-trophic persistence and a causal speed–armour trade-off in the same six evolving worlds. The stronger four-specialist and 50%-collapse criteria remain open. [Matched populations, tissue and assays](/home/karolito/evolution/analysis/biomechanics_v2/results.json) · [Exact individual records](/home/karolito/evolution/analysis/biomechanics_v2/observations.json.gz)

## 60 Hz and the product boundary

The replay moves **500 bodies for 1,800 ticks** at 1/60 s. It applies forward, lateral and yaw demands, muscle power and charge limits, angular and translational drag, a spatial broad phase, pairwise normal collision impulses, local serial mouth contacts, tissue assimilation and a full kinetic/chemical ledger audit every tick. Incoming food starts at rest. Growth conserves linear and angular momentum and sends the kinetic difference to heat. Stable-ID contact and claim order follows independent fixed-size motor chunks. The contact arena uses discrete circular collisions on a 16 m torus to make collisions frequent.

| Workers | Three runs, ms/tick | Median | State and ledger digest |
|---:|---|---:|---|
| 1 | 0.145385, 0.146221, 0.144418 | **0.145385** | `9598392111308635418` |
| 4 | 0.101063, 0.0961162, 0.0977466 | **0.0977466** | `9598392111308635418` |

Each replay resolved **8,813 collision impulses** and **6,215 bite transfers**. The digest includes pose, velocities, charge, tissue allocation, brood, mouth carry, carcass stocks, patch stocks and dissipated heat. The same build repeated the six-hour ecology output for seed 101, and every 24-hour trajectory reproduced its six-hour census prefix exactly. The timing measures the standalone mechanics and feeding workload. Engine scheduling, integrated perception, Windows and Godot frame time still need product measurements. [Benchmark source](/home/karolito/evolution/analysis/biomechanics_v2/bench.inc) · [Timing samples](/home/karolito/evolution/analysis/biomechanics_v2/results.json)

### C++20 replacement contract

These are the four compiled data types. `Count` is `std::int64_t`. `Genome` holds target adult kg, six ordered mass fractions and the permanent gut enzyme split. A carcass ID remains stable across vector compaction. A production adapter should use the project's existing stable entity ID width and version it in the snapshot and save schemas. [Standalone header](/home/karolito/evolution/analysis/biomechanics_v2/biomechanics_v2.h:42)

~~~cpp
struct BodyBudgetV2 {
    int grams;
    Count charge_uJ;
    int brood_g;
    Genome allocation;
};
struct LocomotionWrenchV2 {
    double forward, lateral, yaw;
};
struct CarcassPoolV2 {
    int id, patch, grams;
    Count energy_uJ;
    int death_round, killer;
    double surface_N_m;
};
struct SolarPatchFluxV2 {
    int plant_g, mineral_g;
    Count incident_uJ;
    Count excitation_uJ;
};
~~~

| Existing consumer or owner | Concrete V2 handoff |
|---|---|
| `body_plan.cpp` and `phenotype_builder.cpp` | Decode heritable size, normalized shares and enzyme allocation once. Realized grams and reserve are authoritative. `express` derives geometry, inertia, power, aperture, bite and digestion from that budget. Replace the old speed, combat, RGB digestive and stage-energy derivations on the V2 path. The lifecycle supplies development targets. Only funded transfers change stocks. [Body derivation](/home/karolito/evolution/sim/src/genetics/body_plan.cpp:296) · [Phenotype assembly](/home/karolito/evolution/sim/src/genetics/phenotype_builder.cpp:416) |
| `AffinityBrain` and motor/physics | Keep 42 inputs and 8 outputs. Ports 0–2 are thrust, turn and brake. Translate thrust into body-forward force, turn into requested lateral force and yaw torque, and brake into force opposite measured velocity. Project the combined command once. Expose actual speed and yaw through the existing kinematic inputs. Ports 3–4 open the mouth and request a contact strike on its physical surface. Commit one impulse and one debit before collision resolution. There is one owner for moving kinetic energy. [Ports](/home/karolito/evolution/sim/include/evolution/sim/brain_contract.h:17) · [Existing motor commit](/home/karolito/evolution/sim/src/motor_system.cpp:630) |
| `RawOpticsV1` and neural work | Pass total aperture and admitted bilateral exposures. Retain its existing spectral split, reflection parity, detector noise and pooled optical ports. `sensory_grant` gives one detector bin per 2.5 mm², 20,000 work units/s/g eye-neural tissue, 32 operations per ray and 1 µJ per admitted operation. Debit the shared grant before retina and network evaluation. For paired exposures request mirror pairs and handle a center bin explicitly. Supply zero exposures when the grant is empty. A funded runner admitted 12 rays plus 10,000 neural operations for 10,384 µJ, an empty reserve admitted zero. Its eye tissue also incurs basal upkeep. [Grant](/home/karolito/evolution/analysis/biomechanics_v2/biomechanics_v2.h:111) · [Optical contract](/home/karolito/evolution/analysis/raw_optics/findings.md) |
| `CompactionGrid` and wind plumes | Post-physics emit a grounded path segment with start/end, stable ID and actual \(M_t\). Clip it by cell and deposit \((M_t/M_0)L_i\) on the existing trail interface. A stationary turn deposits zero distance. The plume solver consumes local funded secretion through signal ports 6–7, advances its own wind transport, and returns bilateral concentrations. Capture the committed secretion debit once. Body code neither reads a trophic label from a trail nor writes the wind field. [Trail law](/home/karolito/evolution/analysis/ecology_trails/findings.md) · [Plume contract](/home/karolito/evolution/analysis/ecology_plumes/findings.md) |
| Carcasses, plants and economy | Transfer charge, bound energy and mineral into one persistent corpse at the death site. Deposit the kinetic remainder according to whether the corpse moves or stops. Allocate bites in stable order, retain a mouth's object ID until it is lost, then decay residuals into local soil. Book emission, reflection, heat and storage deltas in the same transaction. A 64 kg jaw fixture with 42% jaw tissue processes the reference runner carcass at **57.600 g/s** and the plated tank carcass at **11.856 g/s**. [Current carcass system](/home/karolito/evolution/sim/src/carcass_system.cpp) · [Accounting boundary](/home/karolito/evolution/sim/include/evolution/sim/energy_economy.h) |
| Godot snapshot and 3D mesh | Export `visual(body, shape)` on each expressed-body revision through `CreatureRenderInstance`. The footprint is \(0.28x_t\) by \(0.12x_t\), shell extrusion is \(t_s\), four limb radii are \(\sqrt{Mu/(4\cdot1050 b\pi)}\), and mouth diameter is \(2\sqrt{\dot g_{\rm gape}/(30000\pi)}\). Each eye diameter is \(2\sqrt{A/(2\pi)}\). Reserve volume is \(Ms/900\) m³ and embryo volume is \(M_{\rm brood}/1000\) m³. These dimensions position shell, limbs, eyes, jaw and belly inside the shared envelope. Render pigment independently. Cache immutable genome inputs separately from funded growth and brood revisions. The existing renderer buckets six archetypes and caches meshes by archetype, so these extra instance dimensions need a versioned mesh/shader and native packet update. [Visual projection](/home/karolito/evolution/analysis/biomechanics_v2/biomechanics_v2.h:99) · [Snapshot](/home/karolito/evolution/sim/include/evolution/sim_api/sim_snapshot.h:95) · [Packed native fields](/home/karolito/evolution/game/native/evolution_sim/src/evolution_sim_node.cpp:322) · [Renderer buckets](/home/karolito/evolution/game/scripts/CreatureRenderer.gd:48) |

Version the body/energy save independently of the brain port schema. A V2 checkpoint needs charge and grams, embryo, body allocation, pose and angular momentum, carcass identity and energy, patch mineral/plant/excitation, and the deterministic scheduling phase. Historical replays require their original rules. An import can express a legacy body target, then fund the realizable fractions from the actually available matter and chemical energy and record the conversion. An unpaid adult stage multiplier cannot reconstruct missing reserves. The deliverable compiles these V2 contracts and fixtures in isolation. Production source and live Godot integration were outside the read-only experiment.

Validate finite nonnegative shares, supported mass and charge bounds at genome import and checkpoint decode before the physics path reads them.

The initial matched runs exposed the need for exact composition shares and for charging local search and rotation time. Seeds 101–106 were rerun after those implementation changes. Seeds 211–216 were first used with the finalized population law. The entire uncompressed observation payload has SHA-256 `71577396090af14e3a8a6978361b5297156f277aeec5735c9b4995c48544e6ee`. [Raw observations](/home/karolito/evolution/analysis/biomechanics_v2/observations.json.gz)


