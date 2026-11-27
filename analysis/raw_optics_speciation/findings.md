# Sexual isolation, warning signals and edible mimics under RawOpticsV1

**Two self-replacing color branches formed from one sexual founder distribution in 6/6 seeds.** In mixed local courts, 43.61% of eligible encounters crossed the two endpoint color groups. Those pairs produced 0.564% of offspring. Equalizing the courtship image raised the latter fraction to 26.10%. In separate endpoint experiments, each branch grew from 64 founders to at least 116 descendants of its own color class after twelve generations.

**A rare warning allele survived substantially more often when its bearer could survive a bite and the attacker could learn.** From one carrier among 350 prey, 23/48 introductions still had carriers after 72 rounds. The counts fell to 4/48 with memory reset and 7/48 with lethal first contact. Quantitative pigmentation evolved independently in edible prey. An average of 15.15% became exact six-port metamers of the defended model. One seed produced none in the measurement window. Starting with all edible animals expressing the full signal failed to reverse its predominance within 300 rounds. The experiment establishes finite-horizon persistence and frequency-dependent protection. A stable interior mimic frequency remains open.

The experiments are two separate sexual-prey microcosms. The speciation arena uses optical predation hazards and a shared mating range. The warning arena uses reproducing predators and two feeding surfaces between which predators travel. The original material and finite-retina law supplies the optical probabilities in both. Measurements come from these standalone arenas. [Raw optical law and foundational experiment](../raw_optics/findings.md) · [Native kernels and demography](speciation_arena.cpp) · [Runner and exact checks](speciation_mimicry_poc.py)

## Sexual population and disruptive selection

Each founder draws four independent middle-band alleles, each distributed as 0.5 + 0.38(U−V) for independent uniforms. Green reflectance is G = 0.10 + 0.68 times their mean. The convolution of symmetric triangular densities is unimodal with mean 0.44. Patch assignment is independent. Two unlinked diploid loci encode pigment. A third encodes tolerance. Each child inherits a randomly selected copy from each parent at each locus, with probability 0.10 of a bounded triangular increment per copy. Step sizes are 0.32 and 0.12 for pigment and tolerance. Founders express a tolerance of one mismatch in four. All integer tolerances from zero to four are reachable.

Eight adjacent patches form a ring with alternating backgrounds H = 0.18 and 0.70. Two independent optical strikes precede feeding. With b = 0.66/0.28, a = 0.88 × 0.78 and d = |G−H|, survival is exactly

```text
x = min(1, b d)
S(d) = [1 − a (2x − x²)]².
```

Coverage is 0.66 and the chance of a strike given a green event is 0.88. The two-tap response, saturation and 0.78 aperture are the original retina's green marginal. In the unsaturated interval put u = 1−bd and v = 1−a+au². Then S'' = 8a²b²u² + 4ab²v > 0. Under equal habitat exposure, the central phenotype has zero first derivative and positive curvature 9.4921. Parents at the two optima have average survival (1+0.098345)/2 = 0.549172. Their additive midpoint offspring survive with probability 0.173453. This is disruptive viability selection with ordinary Mendelian offspring. A homogeneous background of 0.44 instead has a survival maximum at the midpoint. The derivatives describe optical viability. Mating and resource limitation also enter realized reproduction.

Each surviving cohort shares up to 1,290 food quanta per patch, with intake capped at 210 per animal. Adults move to a neighboring court with probability 0.22. In each of 16 bouts, eligible adults pay one quantum and enter one of three local meeting cells at random. Random arrival order pairs successive occupants within each cell. An odd last arrival finds nobody. Each accepted pair pays ten quanta per parent per child, with at most four children per bout. Each hatchling carries 20 structure quanta. Eggs return to a randomly chosen parent's nest, followed by 0.10 neighboring-patch dispersal. Semelparous adults return their remaining structure and reserve to the common pool. The patch return of eggs is a substantive ecological assumption. Sympatry here means overlapping mating ranges with microhabitat structure.

### The courtship gate and mate scarcity

During near contact the visible rim is the chooser's own coated forelimb, beside the partner's visible flank. A private physical viewing pose supplies a self-reference. With full coverage, define x = min(1, |G₁−G₂|/0.28) and p = 0.78(2x−x²). Each chooser counts four independent green events. Given integer tolerance k, let F(k,p) be the binomial(4,p) cumulative probability through k. The exact two-sided acceptance probability is A = F(k₁,p)F(k₂,p). Full contrast with k₁ = k₂ = 1 gives A = 0.001264821. With identical surfaces A = 1. Tolerance can recombine freely. The target of ecological selection and the physical mate reference are the same coating. Recombination cannot unlink an animal's visible forelimb from its own coating allele. It can produce midpoint coats and change the gate. The self-referencing reflex is supplied to the founders. Its evolutionary origin was outside this experiment.

For n funded arrivals in a court with M meeting cells, the expected number of odd cells is M[1−(1−2/M)ⁿ]/2. Exchangeability gives the exact probability of a focal animal pairing, P = 1−M[1−(1−2/M)ⁿ]/(2n). Conditional on pairing, each other arrival is equally likely. With k suitable peers among n−1 and identical mutual acceptance A, the one-bout hazard is h = PkA/(n−1). It is zero for a singleton. For a fixed cohort replenished between bouts, K independent draws, survival S and one funded litter B shared between two parents, replacement requires

```text
(S B / 2) [1 − (1−h)ᴷ] > 1.
```

At S = 1, B = 4 and K = 16, h must exceed 0.042397. At n = 12, M = 3 and five perfectly matched peers, h = 0.397727. Poisson encounters give the analogous critical exposure −log(1−1/Rmax). In the live arena adults spend down reserve, so independent identical hazards across the full season would be an approximation. For its first funded litter the exact identity uses the product of conditional failure probabilities given no earlier litter. For all litters, expected hatchlings per initial adult equal the sum of expected funded children from all realized pairs divided by the initial census. The withdrawal experiments test replacement with the actual spending, encounters and segregation. Finite demographic noise allows extinction even where expected replacement exceeds one.

### Gene flow and the common garden

Low means G < 0.34 and high means G > 0.54. These thresholds appear only in measurement and endpoint interventions. Main census fractions pool generations 80–107 within each seed. Encounter and cross-birth counts cover 80–99. At generation 100, extreme individuals receive low- or high-origin neutral markers at 32 unlinked diploid loci. Intermediate founders have unassigned copies. Markers segregate with fresh independent masks each gamete. At generation 107 the foreign fraction is the proportion of assigned copies from the opposite extreme in extreme **parents that actually bred**. Across generations 100–107 we count unique reproducing F1 individuals from two pure pulse pedigrees and reproducing backcrosses from an F1 and a pure pedigree. Unknown or more complex pedigrees can still transmit markers.

At generation 108 the garden enumerates every unordered pair of extreme animals, places each pair in the same contact pose, and integrates its two independent gates exactly. Both classes get an encounter, including animals that occupied different patches. Refusal ratio is (1−A_cross)/(1−A_within). Equalization exposes the same coat as the rim in each courtship view. A raw-image restoration assay on the equalized-run genomes gave 42.70% within and 0.300% cross acceptance. This reversal demonstrates that the equalized arm had bypassed the optical cue. It also shows why the garden alone cannot establish that two demographic branches exist.

| Seed | Mating / ecology | Mean N | Low / middle / high % | Mixed encounters % | Cross births % | Garden accept within / cross % | Refusal ratio | Foreign copies % | F1 / BC breeders | All breeders |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 149 | optical | 387.6 | 49.4 / 0.9 / 49.6 | 45.76 | 0.89 | 77.39 / 1.73 | 4.35 | 0.000 | 1 / 0 | 2267 |
| 149 | equal | 435.6 | 34.3 / 33.8 / 31.9 | 25.10 | 25.59 | 100.00 / 100.00 | — | 20.746 | 43 / 44 | 1612 |
| 149 | flat | 396.5 | 2.0 / 96.5 / 1.5 | 0.06 | 0.00 | 95.49 / 2.68 | 21.57 | — | 0 / 0 | 2506 |
| 283 | optical | 389.5 | 49.5 / 1.1 / 49.3 | 44.27 | 0.84 | 69.92 / 1.12 | 3.29 | 0.104 | 2 / 2 | 2206 |
| 283 | equal | 430.0 | 34.0 / 32.6 / 33.5 | 25.10 | 25.39 | 100.00 / 100.00 | — | 24.646 | 55 / 44 | 1743 |
| 283 | flat | 390.8 | 1.9 / 96.3 / 1.8 | 0.12 | 0.00 | 97.40 / 1.52 | 37.91 | — | 0 / 0 | 2497 |
| 419 | optical | 306.5 | 31.2 / 0.2 / 68.6 | 35.51 | 0.28 | 65.95 / 0.47 | 2.92 | 0.000 | 0 / 0 | 1744 |
| 419 | equal | 436.0 | 31.8 / 34.3 / 33.9 | 25.89 | 26.74 | 100.00 / 100.00 | — | 19.897 | 36 / 27 | 1634 |
| 419 | flat | 388.0 | 1.8 / 96.5 / 1.7 | 0.42 | 0.03 | 89.24 / 3.51 | 8.97 | — | 0 / 0 | 2420 |
| 557 | optical | 385.5 | 49.9 / 0.7 / 49.4 | 46.15 | 0.66 | 73.86 / 0.74 | 3.80 | 0.000 | 0 / 0 | 2217 |
| 557 | equal | 435.4 | 35.2 / 32.1 / 32.7 | 25.32 | 25.99 | 100.00 / 100.00 | — | 22.585 | 39 / 28 | 1699 |
| 557 | flat | 388.5 | 1.2 / 97.6 / 1.2 | 0.20 | 0.00 | 91.21 / 0.67 | 11.30 | — | 0 / 0 | 2507 |
| 683 | optical | 381.3 | 49.6 / 0.4 / 50.0 | 45.99 | 0.32 | 69.94 / 0.27 | 3.32 | 0.175 | 2 / 0 | 2242 |
| 683 | equal | 433.9 | 32.6 / 34.6 / 32.8 | 26.14 | 26.90 | 100.00 / 100.00 | — | 26.867 | 40 / 41 | 1635 |
| 683 | flat | 391.1 | 1.6 / 97.0 / 1.4 | 0.16 | 0.01 | 98.87 / 1.70 | 86.99 | — | 0 / 0 | 2487 |
| 821 | optical | 336.6 | 57.4 / 0.3 / 42.2 | 44.01 | 0.40 | 67.06 / 0.32 | 3.03 | 0.000 | 0 / 0 | 1952 |
| 821 | equal | 436.4 | 33.7 / 33.9 / 32.5 | 25.48 | 26.01 | 100.00 / 100.00 | — | 29.695 | 49 / 39 | 1633 |
| 821 | flat | 390.3 | 1.3 / 97.0 / 1.6 | 0.05 | 0.00 | 78.25 / 0.23 | 4.59 | — | 0 / 0 | 2478 |

The optical arm averaged 70.69% within-branch and 0.775% cross-branch acceptance. It produced 5 breeding F1 and 2 breeding backcross individuals among 12,628 breeders in the ancestry window. Equalization produced 262 and 223 among 9,956. Foreign neutral copies averaged 0.0466% and 24.07% respectively, weighting seeds equally. Marker assignment covered 100% of sampled copies in the optical arm and 89.55% under equalization. In the flat arm only 1.59% of copies in the sampled extreme breeders were assigned on average. Its 96.84% middle phenotype fraction and sparse extreme pairs make a two-lineage gene-flow estimate uninformative. The flat garden still detects the founder comparison reflex in the few individuals far apart in color.

| Seed | Founder tails / 400 | Final N | Low fork | High fork | Full N range |
| --- | --- | --- | --- | --- | --- |
| 149 | 29 | 396 | 267 | 247 | 347–407 |
| 283 | 14 | 406 | 203 | 215 | 331–426 |
| 419 | 22 | 287 | 116 | 207 | 265–400 |
| 557 | 24 | 388 | 231 | 195 | 358–411 |
| 683 | 20 | 375 | 202 | 218 | 346–412 |
| 821 | 16 | 346 | 238 | 148 | 308–421 |

Each fork keeps a random 64 endpoint animals in the stated extreme, preserves their locations, returns all removed biomass to the ledger and runs the entire landscape for twelve more generations. Recovery counts include only descendants still in that extreme. A one-animal withdrawal reached zero offspring in every arm and seed. All six optical cohorts retained both branches. Seed 419 had ten of its 28 late censuses below 300 and ended at 287. The optical late mean was 364.5 hatchlings, with fewer individuals surviving to breed. The 108-generation observation and the twelve-generation withdrawals establish finite replacement and incomplete isolation. They give no universal establishment probability or permanent species boundary.

**Attacks A and B.** The initial development arena fed early arrivals first. On seeds 7, 31 and 53 all three optical populations went extinct. In that design equalization could also leave a single extreme. Dividing a patch's finite harvest among simultaneous survivors spread reproductive reserve across more adults. Larger shared courts then allowed the local search law to operate while retaining empty-cell failures. Cue equalization in the final design exposes the residual effects of nest return and ecological sorting. Habitat flattening removes the positive curvature. These interventions distinguish three contributions that a spatial map alone would conflate.

## Warning coloration and edible mimicry

Two physically separated 12 × 16 feeding surfaces each support one sedentary grazer per occupied site. Sexual gametes and young disperse horizontally on their own surface. A mobile generalist hunter can forage on either surface. The upper substrate permits grazers to divert one food quantum per round into a gland with capacity two. The lower substrate lacks that precursor. Defense is diet-dependent and rechargeable. Its evolutionary origin and the origin of the two substrates are supplied ecological conditions. This layout prevents migration of a warning allele into the edible population and exposes both populations to shared attackers. An early single-surface experiment allowed color alleles to spread through mating between consumers of different diets, making independent mimic evolution ambiguous.

The 350 prey start with a fixed amount of coating. Eight random upper-surface prey carry one dominant allele for an opaque film. The edible population starts at zero deposition. At round 72 an unlinked quantitative deposition locus starts mutating in newborns on **both** surfaces, with probability 0.20 per inherited copy and increment 0.40(U−V), clamped to [0,1]. This timing gives the original allele a separately identifiable rarity test. Opaque film gives z = 1. Otherwise z is the greater of the two inherited depositions. A large z has the same construction cost as a small z because it changes reflectance of the fixed coat. The rare original allele is never reintroduced. Counts of its carriers distinguish persistence from a later similar phenotype.

A grazer pays upkeep of one and takes up to eight food quanta, filling a reserve of at most 42. A two-round-old requester needs 22, spends one on its attempt, and samples one neighboring mate site. A funded mate must have 21 and both must reach a vacant nest. Each parent contributes ten to the newborn. Maximum age is 44. The 32 founder hunters begin with 42 each. Hunters compete for 16 carrion quanta per horizontal patch per round, take up to twelve, pay upkeep of four, and make at most one local visit each. A surviving hunter with at least 84 splits off a naive offspring carrying 42. Hunters reproduce asexually and die by age 32 or when reserve falls below nine. Grazers reproduce sexually in both experiments. Finite resources and site vacancies constrain abundance. All births debit their parents.

### Detection, taste and a bounded memory

With constant illumination, a static rim B = (0.44,0.18,0.12) surrounds solid prey material (R,0.18+0.28z,0.88−R). R is 0.40 on the upper substrate and 0.48 below. Both obey the original pigment budget. Upper and lower material have equal-magnitude red contrast. The resident observer has q = 1. At full coverage its red event has probability 31/256 and the independent green event probability is 0.78(2z−z²). The per-frame detection chance consequently rises from 12.11% for z = 0 to 80.66% for z = 1. This is a conspicuous signal to a naive hunter.

A visit gives up to seven frames on the same nearby body. A visible event launches a bite unless the sum of active remembered outcomes on its lit red and green inputs is negative. With neither event a physical touch launches a blind bite with probability 0.26. Two private memory entries store the last signed reserve change on each active band and expire 64 frames after the bite. An unlit band receives no update. A blank exposure has no feature that the avoidance reflex can recall. The particular motor reflex reads two of the six physically available outputs. A general controller could learn to use apparent extent as well.

One gland quantum discharges on oral contact and eight predator reserve quanta go to the environment as handling/detoxification cost. The prey survives that release with probability s = 0.96. With an empty gland, a bite kills and the hunter receives up to six of the prey's quanta. Remaining tissue returns to the environment. The memory update uses the attacker's actual net energy change. The lethal-contact ablation sets s = 0 while retaining the negative experience and discharge. Learned avoidance can therefore still protect **another** individual. The reset ablation clears experience before every decision. The visit-reset treatment clears it only when a new visit begins.

### When a rare signal pays

For a naive funded hunter visiting a prey with two doses, each surviving path contains j = 0, 1 or 2 successful releases. Its survival probability is exactly a quadratic in s. Enumerate the four mask probabilities, the remaining frames, doses, and time until each band's last negative outcome expires. A skipped bite advances time. An attempted defended bite consumes a dose and contributes one power of s. An attempted undefended bite contributes zero surviving paths. The Python runner computes the coefficients with rational arithmetic. In a full seven-frame visit the signaled-minus-cryptic survival difference is

```text
−0.04922765 + 0.34904056 s − 0.00881601 s².
```

The displayed coefficients are rounded. The exact polynomial changes sign at s ≈ 0.1415431, with its other root above 39. At s = 0.96 survival is 86.8945% for the signal and 59.1218% for the cryptic prey. In one frame the two probabilities are 96.5723% and 98.6016%. At seven frames with memory reset they are 0.0903% and 50.2352%. The local benefit survives complete population rarity because it can accrue to the individual that supplied the first adverse outcome. A single bite per visit removes this within-victim mechanism. An independent native check ran 20,000 naive visits per appearance and treatment. Observed cryptic/signaled survival was 58.855%/86.795% with learning, 49.910%/0.105% with reset and 4.730%/0% with lethal first contact. The runner checks all six measurements against the exact recurrence.

At s = 0.96, reducing memory expiry H to 1 through 8 frames gives signal-minus-cryptic survival of −50.14, −51.09, −33.16, −1.09, +1.77, +11.81, +27.77 and +27.77 percentage points. Five frames is the first beneficial horizon in this fixture. If a surviving animal has B units available for future activity and must replenish spent doses at c each, the signaled-minus-cryptic expected surviving reserve is B × 0.277726 − c × 0.318829. A positive difference requires c/B < 0.87108. The second coefficient counts released doses weighted by survival. This calculation prices a subsequent complete refill. The live arena replenishes at most one dose per round, and implements the real transfers.

Cross-individual learning additionally requires a prior adverse outcome within both the observer's age and memory horizon. In a calibration with constant independent adverse-cue probability u per frame, the probability of at least one such sample is 1−(1−u)^min(age,H−1) when age counts preceding frames. Later competing bites can overwrite a slot. In the live baseline there were 621–679 genuinely naive predator births per seed over 620 rounds. Resetting memory on each visit preserved much of the warning advantage but undermined mimic protection. With lifespan shortened from 32 to nine rounds the predator guild disappeared in 6/6 seeds. Births failed to replace deaths under that energy budget, so that treatment cannot measure an equilibrium of rapid predator turnover.

| Seed | Contact treatment | N | Original at 72 / 620 | Upper bright % | Edible bright % | Exact edible match % | Mean six-port TV | Model deaths / visits | Mimic deaths / visits |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 149 | learn | 397.5 | 55 / 185 | 94.22 | 52.92 | 14.24 | 0.669 | 67 / 1366 | 421 / 774 |
| 149 | reset | 381.7 | 0 / 0 | 0.00 | 1.71 | 0.34 | 0.777 | 0 / 0 | 17 / 17 |
| 149 | lethal | 390.4 | 17 / 109 | 89.09 | 81.51 | 17.07 | 0.646 | 772 / 1379 | 671 / 1253 |
| 283 | learn | 397.3 | 6 / 177 | 89.09 | 70.18 | 17.84 | 0.641 | 66 / 1303 | 553 / 1024 |
| 283 | reset | 379.7 | 0 / 0 | 0.01 | 12.94 | 3.98 | 0.749 | 1 / 1 | 140 / 140 |
| 283 | lethal | 388.9 | 0 / 0 | 76.62 | 78.67 | 37.16 | 0.490 | 672 / 1219 | 705 / 1264 |
| 419 | learn | 397.2 | 11 / 175 | 94.92 | 62.98 | 22.81 | 0.602 | 67 / 1362 | 464 / 870 |
| 419 | reset | 380.3 | 3 / 0 | 0.00 | 8.38 | 0.62 | 0.775 | 0 / 0 | 68 / 68 |
| 419 | lethal | 391.8 | 7 / 173 | 95.39 | 78.24 | 40.08 | 0.459 | 818 / 1484 | 633 / 1192 |
| 557 | learn | 393.5 | 12 / 124 | 65.64 | 3.60 | 0.00 | 0.780 | 44 / 1034 | 40 / 66 |
| 557 | reset | 381.4 | 0 / 0 | 0.00 | 1.19 | 0.00 | 0.780 | 0 / 0 | 14 / 14 |
| 557 | lethal | 388.4 | 0 / 0 | 52.37 | 72.30 | 24.33 | 0.590 | 421 / 744 | 523 / 948 |
| 683 | learn | 398.3 | 23 / 166 | 89.33 | 59.20 | 19.06 | 0.631 | 61 / 1367 | 487 / 924 |
| 683 | reset | 380.5 | 0 / 0 | 0.00 | 0.22 | 0.03 | 0.780 | 0 / 0 | 2 / 2 |
| 683 | lethal | 388.9 | 0 / 0 | 77.97 | 59.01 | 27.02 | 0.551 | 672 / 1217 | 571 / 992 |
| 821 | learn | 397.7 | 13 / 178 | 94.09 | 68.88 | 16.92 | 0.648 | 74 / 1420 | 565 / 987 |
| 821 | reset | 380.9 | 0 / 0 | 0.00 | 8.47 | 3.06 | 0.756 | 0 / 0 | 97 / 97 |
| 821 | lethal | 389.0 | 0 / 0 | 69.93 | 54.04 | 13.87 | 0.672 | 605 / 1060 | 466 / 784 |

Here bright means z ≥ 0.75. Upper and lower fractions classify by feeding surface. Visit mortality classifies by actual gland stock at the start of the visit, allowing discharged upper-surface animals to be edible. Late fractions use rounds 520–619. Zero visits provide no mortality estimate. The full arena's late mean was 396.92 animals. The original warning allele survived to round 620 in 6/6 learning, 0/6 reset and 2/6 lethal runs. Its mean counts at round 72 were 20.0, 0.5 and 4.0 from eight carriers. In the lethal arm, quantitative mutants later supplied additional bright models, including in seeds that lost the original allele. Lethal contacts still permit population-level learning, especially at high signal frequency.

Across late visits, 4.83% of bright defended prey died versus 20.77% of cryptic defended prey. Death rates were 54.47% and 70.42% for bright and cryptic edible prey. These pooled mortality rates describe actual local visits with different exposure histories. The standardized frequency assay below gives each phenotype the same incoming predator histories. Development seeds were 7, 31, 53, 67 and 89. All six evaluation seeds are shown. All requested main treatments retained prey and hunters. No quasi-stationary conditioning or survivor-only seed filtering was applied.

**Singleton challenge.** In 48 additional matched seeds (1201–1248), all pigment mutation was still off over the 72-round observation. Exactly one heterozygote started among 350 prey. Learning, reset and lethal contact gave survival of 23, 4 and 7 lineages respectively. At least two carriers remained in 22, 2 and 7 trials. Total carrier counts across all 48 trials, including extinctions, were 95, 7 and 38. Selection favored the signal in expectation over this horizon while 25/48 full introductions failed.

### Exact metamers, shifted views and mimic load

At z = 1 the upper and lower solid surfaces have equal retinal red contrast, equal green contrast, and zero visible blue for q = 1. For every shared pair of exposure tickets the event bits, detected spatial pattern, temporal change and apparent extent coincide in the calibrated static view with registered previous background. Their six-port distributions have total variation distance TV = 0. A blue-only eye observing the same surfaces has a blue-event probability difference of exactly 0.125. Thus TV ≥ 0.125 for the shifted observer. This claim applies to the specified footprint and history.

For 0 ≤ z ≤ 1 the green-event TV from the exact model is 0.78(1−z)². When the digitized green magnitude is below 255 the full-port TV is 0.78, because every green-positive model event has full apparent support/change and the corresponding mimic event has less. When the digitized magnitude reaches 255, green-rate TV is the remaining difference. Averaging individual distances compares each edible prey separately to the common defended reference. In the full runs the mean green-event TV fell from 0.78 to 0.1304, compared with 0.4070 under reset. Full-port TV fell to 0.6619. A mean 52.96% of edible prey became bright and 15.15% were exact metamers. Seed 557 produced only 3.60% bright prey and zero exact matches. The independent quantitative locus, physical exclusion of the original allele, matched reset arm and shifted-view calculation distinguish convergent appearance from gene flow and general pigment drift.

For the attacker's first bite let p be the **defended fraction among exchangeable signaled contacts**, G the energy obtained from an edible bite and D the energy lost on a defended bite. Its expected signed return is (1−p)G−pD. With a full six-quantum edible gain and eight-quantum discharge, the break-even defended fraction is 3/7 and the corresponding edible fraction is 4/7. This sign convention matters. With depleted prey or variable doses the exact criterion uses conditional mean gains and losses. That calculation is the energetic indifference point for the bite. The two-entry controller stores last outcomes and the experienced contact composition depends on prior attacks. Neither an abrupt behavioral threshold at 3/7 nor a census cap at 4/7 follows from this identity.

The frequency garden kept appearance, visibility and starting reserves fixed. Each paired probe used a copy of the same predator's memory for one two-dose model and one edible mimic. Its memory then advanced through one genuine training visit to a randomly drawn signaled prey. Training histories reset every 32 visits. Each composition used 12,000 pairs and every replacement was debited to the energy pool.

| Defended share of training visits | 0% | 25% | 50% | 75% | 100% |
| --- | ---: | ---: | ---: | ---: | ---: |
| Model death per probe | 13.36% | 5.99% | 4.67% | 4.14% | 3.39% |
| Mimic death per probe | 100.00% | 59.44% | 51.38% | 46.83% | 43.80% |

**Attack on stability.** For each full endpoint, two counterfactual continuations set every edible individual's two quantitative copies to zero or one, leaving the predators, memory, reserves, models and subsequent mutation process intact. These interventions change optical allocation at fixed coating mass. The table gives the final 50 rounds of a further 300. Both model and mimic populations persisted. The high-start edible fraction stayed above 91% in every seed. The low-start fraction recovered to only 5–40%. This demonstrates long-lived coexistence and a cost to model protection when mimics are common. Convergence to an attracting interior evolutionary equilibrium failed this recovery test.

| Seed | Low-start edible % | High-start edible % | Upper bright %, low / high starts |
| --- | --- | --- | --- |
| 149 | 36.6 | 94.3 | 99.2 / 98.8 |
| 283 | 27.7 | 94.1 | 93.0 / 100.0 |
| 419 | 5.4 | 91.2 | 99.2 / 99.5 |
| 557 | 24.2 | 93.8 | 94.4 / 87.3 |
| 683 | 40.3 | 96.4 | 97.7 / 94.6 |
| 821 | 20.5 | 96.9 | 99.6 / 97.1 |

**Other adversaries.** Columns within cells follow seeds 149, 283, 419, 557, 683, 821. The one-frame intervention removes repeated handling. Visit reset retains within-visit learning and removes carryover to new prey. The lifespan intervention allows normal learning until death. Removing the physical gland eliminates prey entirely while subsidized scavengers persist. Its edible fractions are undefined. Guild extinction is an outcome, with zero rescued or replaced populations.

| Arm | Original lineage at 620, by seed | Edible bright %, by seed | Final hunters, by seed | Prey extinct |
| --- | --- | --- | --- | --- |
| one_frame | 0, 0, 10, 25, 0, 0 | 0.9, 0.3, 0.1, 0.9, 2.0, 1.1 | 36, 33, 38, 36, 37, 33 | 0/6 |
| visit_reset | 150, 174, 168, 167, 182, 158 | 10.6, 4.9, 2.6, 0.8, 32.2, 16.1 | 22, 27, 25, 20, 16, 25 | 0/6 |
| life_9 | 0, 0, 0, 0, 90, 5 | 6.0, 0.2, 2.9, 1.8, 6.7, 6.1 | 0, 0, 0, 0, 0, 0 | 0/6 |
| no_gland | 0, 0, 0, 0, 0, 0 | —, —, —, —, —, — | 36, 38, 40, 37, 35, 38 | 6/6 |

**Access to models.** A second perturbation starts edible animals as random homozygous mixtures with 10% or 90% bright individuals. Hunters can reach the upper sheet with probability 0.10, 0.20, 0.35 or 0.50 per visit. These matched continuations last 800 rounds. Each entry averages the last 100. At 35% and 50% access both perturbations led to high mimic prevalence with some cryptic edible prey remaining in every seed. At 10% the edible population went extinct in all twelve continuations. At 20% access starting composition affected establishment. The observed high-frequency coexistence depends on exposure to defended models. Sustained mutation and finite horizons leave its mutation-free equilibrium unresolved.

| Upper access | Edible survivors, low / high starts | Bright edible %, low-start survivors | Bright edible %, high-start survivors |
| --- | --- | --- | --- |
| 10% | 0/6 · 0/6 | extinct, extinct, extinct, extinct, extinct, extinct | extinct, extinct, extinct, extinct, extinct, extinct |
| 20% | 4/6 · 6/6 | extinct, 91.8, extinct, 94.9, 86.0, 85.5 | 77.9, 89.2, 79.3, 94.8, 97.4, 87.9 |
| 35% | 6/6 · 6/6 | 86.9, 85.3, 92.2, 92.2, 79.0, 90.5 | 88.6, 93.4, 87.7, 94.9, 82.7, 83.9 |
| 50% | 6/6 · 6/6 | 90.0, 84.2, 90.3, 90.7, 87.6, 83.8 | 96.7, 87.7, 95.1, 94.3, 83.8, 94.2 |

## Physics-agnostic C++20 boundary

The following is the proposed product adapter. It consumes prepared physical footprints, integer energy transactions and the existing motor commands. The native PoC implements the equivalent transduction, court decision and bite update. The engine and viewer were read-only.

```cpp
struct MateChoiceOpticsV1 {
    std::uint8_t tolerance;    // expressed diploid threshold, 0..4
    std::uint8_t frames;       // reset on loss of the physical presentation
    std::uint8_t green_hits;
};
struct ContactOutcomeMemoryV1 {
    std::array<std::int8_t, 2> net;       // last measured oral net in R, G
    std::array<std::uint64_t, 2> expiry; // active while frame < expiry
};
struct OralTransferV1 {
    std::int32_t intake, handling_debit, gland_release, tissue_to_environment;
    bool prey_survived;
};
```

1. Opt in to the versioned RawOpticsV1 42-input / 8-output contract. Pool red L/R into slots 12/13, green into 14/15, blue into 16/17, detected pattern into 18/19, change into 20/21 and extent into 22/23, using the existing mirror table. Slots 4/5 remain intake trace and reproductive readiness. Inputs 10 and 41 must be restricted to actual touch or zeroed in these fixtures. Zero semantic nearest-mate, target-lock and diet-dependent visual shortcuts. Keep the old semantic contract under its old version. The current engine populates the mate pair from the bearing of a ready mate. [Port enums and parity](../../sim/include/evolution/sim/brain_contract.h) · [Current sensory adapter](../../sim/src/brain/affinity_brain_step.cpp)
2. Call the unchanged `StepAffinityBrain(compiled,state,inputs,dt,outputs)`. Output 5 > 0 initiates a physical courtship pose. The actuator samples the prepared self-rim view for four exposures on each side of an actual contact, counts the green bits and requires reciprocal completion before one atomic parent-to-child transfer. Losing contact discards the partial presentation. The PoC's funded founders request courtship whenever eligible. Output 4 > 0 requests a bite. Gate that request with the sum of unexpired signed outcomes on the currently lit red/green features. Execute the resolved physical oral contact at reach, then update only the lit entries using intake minus handling debit. A fixed reflex can request a blind strike on touch. Neither gate needs additional neural dimensions, a genome-distance comparison, species information, a classified ray, or identification of the victim by the brain. These are external sensorimotor mechanisms. The PoC does not demonstrate that a freely mutating CTRNN invents them. [AffinityBrain signature](../../sim/include/evolution/genetics/brain_affinity.h) · [Existing attack and courtship output decoding](../../sim/src/brain/affinity_brain_step.cpp)
3. A geometry provider returns at most one visible rim/partner footprint per contacting pair and one nearest strike surface per mouth. It may retain an opaque contact handle outside neural inputs to address the physical transaction and invalidate a broken presentation. A local four-frame courtship takes exactly eight finite green draws per paired decision, eight comparisons, two small counts and two threshold checks when batched. Per physical frame it adds one green-bit accumulation per observer. The learned gate inspects exactly two fixed slots and writes at most two on contact. A warning visit has at most seven reads of each slot. Memory is per animal and starts empty at birth. Integer debit, credit and residual operations per contact have a fixed bound. Per-candidate hot paths are O(1) after geometry supplies the footprint. Raster construction, the world's candidate enumeration, and the common garden's exhaustive O(N²) analysis have separate costs. No call in these laws uses legacy body-plan clamps.
4. Resolve competing courtship/bite commands in deterministic contact order, revalidate both reserves and live handles, and commit each transfer once. Store gland quanta, current presentation, expiry frames and outcomes in authoritative checkpoints. Forelimb/surface occlusion, material and illumination come from the same physical scene visible in the viewer. Mirroring swaps side inputs and preserves green counts and the signed sum. A blind or empty target cannot be filled by the mate matcher.

### Sixty-second acceptance microcosms

The standalone C++ bench executes 3,600 ticks at a nominal 60 Hz. Each tick compares the upper and lower metamer through all six original output ports with shared tickets. It checks a proposed courtship count against four calls to the original `expose`, and cycles an actual memory write at offset 1 in each 100-tick block. A green debit at frame 1 suppresses green through frame 64 and expires at frame 65. Red remains untrained. Exactly 119 of 3,600 single-chooser saturated presentations passed tolerance one for the benchmark seed. The shifted blue-event gap was 0.125. A separate garden of 60,000 paired probe visits and 60,000 training visits runs the physical bite mechanism with reserve and tissue accounting. The runner repeats the complete first-seed ecological output byte for byte.

For integration, run these two deterministic 3,600-tick fixtures in one build tree with one and four workers. Both are proposed engine acceptance tests.

| Fixture | Physical schedule | Acceptance |
| --- | --- | --- |
| Courtship | Two funded agents in the same cell hold courtship output active. Present identical surfaces on ticks 0–1199, an opposite G flank on 1200–2399, and an occluding divider on 2400–3599. Use four-frame disjoint presentations and independent side tickets. Keep a parallel equal-image copy with the same movement and tickets. Refill parental reserve from an audited finite fixture reservoir between presentations. | Identical and equalized visible presentations pass every completed gate. Every opposite-pair decision matches two four-ticket threshold counts bit-for-bit. Divider yields zero children. Every four-child brood moves exactly 40 from each parent into 80 offspring quanta. Stage a simultaneous bite on the last funded parent and require one valid ordered outcome and zero residual. |
| Outcome memory | Present model and mimic to two matched q=1 eyes, then to q=0 eyes. Use seven-frame visits with resets and one-frame visits as separate fixtures. At frames 0, 100, … force an actual funded negative oral contact in a green-only exposure, then probe its recall without further bites until the next block. Include one edible contact in a duplicate fixture. | All six q=1 ports match on each shared ticket. The q=0 blue-event probability difference is 1/8. Negative contact debits eight hunter quanta and one gland quantum. The matching entry suppresses on frames 1–63 after contact, expires at 64, and leaves the other feature unchanged. An edible bite credits up to six from tissue. Newborn memory is empty. Compare full state digests across worker counts and audit the sum after each tick. |

The ecological round is a life-cycle step in the speciation assay and a foraging interval in the warning assay. The 60-second test is a separate actuator/receptor schedule. All ecological rounds enforce a fixed initial total of 1,000,000 integer quanta. The invariants are soil plus every animal's energy, with gland contents added in the warning arena. Bodies, unconsumed reserves, release, handling and death all move quanta between those accounts. The soil pool supplies work/food again under the stated renewal rules. This is an energy-token conservation model without thermodynamic conversion efficiencies.

Reproduce from the repository root with Linux Python 3 and a C++20 compiler.

```sh
python3 -B analysis/raw_optics_speciation/speciation_mimicry_poc.py
```

The runner compiles into an anonymous memory file and emits labeled per-seed data, polynomial checks, physical probes, extinction and replay results. A full measured invocation took 4.15 seconds including compilation. State is deterministic for this build environment. The exact recurrence in Python uses rational arithmetic. No Lean certificate or production build was needed.
