# AffinityBrain Pitchfork Audit and Memory Probes

## Finding

**Yes.** An odd hidden-pair mode can cross a supercritical pitchfork while preserving exact bilateral (Z_2) equivariance. The compiled mirror pair uses shared ligand/receptor genes with sign reflection on the antisymmetric half of the affinity channels. A hidden left/right pair therefore has mirrored rows, equal biases and equal time constants. Per-channel gains are scalars, so they commute with this reflection. The curl matrix is block diagonal on symmetric and antisymmetric channel halves and also commutes with reflection. The relevant construction is therefore symmetric by design, not a side-specific exception. See [brain_affinity.cpp](/home/karolito/evolution/sim/src/genetics/brain_affinity.cpp:188), [brain_affinity.cpp](/home/karolito/evolution/sim/src/genetics/brain_affinity.cpp:234), and [brain_affinity.cpp](/home/karolito/evolution/sim/src/genetics/brain_affinity.cpp:842).

For one pair with odd state (x=(x_L-x_R)/2), let (a) be the developed left-to-left recurrent link and (b) the left-to-right link, including their channel gains. Reflection gives (x_L'=F(a x_L+b x_R)) and (x_R'=F(b x_L+a x_R)), where (F) is the deterministic odd rational tanh. On the odd subspace (x_R=-x_L),

\[
u=w_{odd,self}x, \qquad w_{odd,self}=a-b.
\]

The update is

\[
x_{t+1}=(1-\alpha)x_t+\alpha F(w_{odd,self}x_t),
\qquad \alpha=1-e^{-\Delta t/\tau}.
\]

The Padé expression in `brain_contract.h` has (F'(0)=945/945=1), so the origin multiplier is (1-\alpha+\alpha w_{odd,self}). For every (alpha>0), this is greater than 1 exactly when (w_{odd,self}>1). Since (F) is odd, saturating and increasing, this scalar map then has two nonzero fixed points (\pm x^*). At either nonzero root, (0<F'(w x^*)<1/w), giving multiplier (1-\alpha+\alpha wF'(wx^*)\in(1-\alpha,1)), so both roots are locally stable. Leak changes convergence speed, not the fixed points or the threshold. The formula for (F), its oddness and its saturation are in [brain_contract.h](/home/karolito/evolution/sim/include/evolution/sim/brain_contract.h:172); the synchronous tanh/leak step is in [brain_affinity.cpp](/home/karolito/evolution/sim/src/genetics/brain_affinity.cpp:875).

## Gain Bounds

Affinity genes are bounded by ([-2.5,2.5]), the compiled threshold is clamped to ([0.25,2.0]), and channel gain is clipped to ([-2,2]). With 8 affinity dimensions, the odd subspace uses the four antisymmetric dimensions. With curl disabled, the maximum same-side raw dot product is (4(2.5)(2.5)=25). The two reflected odd links are (+(25-\theta)) and (-(25-\theta)), so

\[
|w_{odd,self}|_{max}=2\,g_{max}(25-\theta_{min})=2\cdot2\cdot24.75=99.
\]

With curl enabled, the antisymmetric receptor field is (r_{eff}=(I+J)r), where the 4-by-4 skew block has entries bounded by 2. Maximizing (t^T(I+J)r) over component bounds (|t_i|,|r_i|\le2.5) and skew entries (|J_{ij}|\le2) gives 100. One maximizing sign pattern has two positive and two negative coordinatewise (t_i/r_i) ratios, giving (t^Tr=0) and four nonzero skew minors of 12.5 each, each multiplied by 2. Thus

\[
|w_{odd,self}|_{max,curl}=2\cdot2\cdot(100-0.25)=399.
\]

These maxima use compiler-admissible θ=0.25. The current mutator keeps θ in ([0.35,1.40]), making its corresponding endpoints 98.6 without curl and 398.6 with curl. These are finite affinity/curl/gain bounds, not a recurrent-link cap. The `edges.reserve(192)` call reserves vector capacity and does not truncate edge weights or edge count. The compile-time weight rule, bounds, and gene clamps are in [brain_affinity.cpp](/home/karolito/evolution/sim/src/genetics/brain_affinity.cpp:25), [brain_affinity.cpp](/home/karolito/evolution/sim/src/genetics/brain_affinity.cpp:307), [brain_affinity.cpp](/home/karolito/evolution/sim/src/genetics/brain_affinity.cpp:280), and [brain_affinity.cpp](/home/karolito/evolution/sim/src/genetics/brain_affinity.cpp:731).

The L1 mutation decay is λ=0.04 per gene at default mutation scales. It subtracts 0.04 from the magnitude of `hid_tx`, `hid_rx`, and curl genes on each mutation, but it imposes no invariant limiting a selected gene to a subcritical value. The mutation step also perturbs those genes, and compiled self-gains above 1 occur in both archived cohorts. It does not prevent these lineages from sustaining supercritical values. See [brain_affinity.cpp](/home/karolito/evolution/sim/src/genetics/brain_affinity.cpp:745).

## Probe Contract

[memory_probes.py](/home/karolito/evolution/analysis/brain_schur/memory_probes.py) reads EVOGCOH1 genomes directly and implements the affinity compilation and synchronous forward pass, including curl, dominant-channel thresholding, modulator-dependent gains, plastic gains, deterministic Padé tanh and exponential leak. It uses exactly 42 inputs. The sensory ports are 14/15 for small-animal vision, 16/17 for large-animal vision, 31/32 for air-plant scent and 33/34 for air-meat scent, matching [brain_contract.h](/home/karolito/evolution/sim/include/evolution/sim/brain_contract.h:15) and [brain_contract.h](/home/karolito/evolution/sim/include/evolution/sim/brain_contract.h:38). This corrects the prior diagnostic's scent indices 32/33.

The visual probes use 10 ticks of one-sided salience 0.8, mirrored left versus right, then 40 all-zero ticks. The scent probes use a 30-tick side-specific plume declining linearly from 0.8 to 0.0267, mirrored left versus right, then 40 all-zero ticks. The rank probe builds a 30-by-40 matrix of Turn trajectories after blank continuation, with histories consisting of 1 through 30 ticks of fixed left air-plant scent 0.8 and zero-padding to 30 ticks. Effective rank is entropy rank (\exp(-\sum_i p_i\log p_i)), with (p_i=\sigma_i^2/\sum_j\sigma_j^2). Max divergence is over prefix plus suffix; integrated divergence is (0.05\sum_t|Turn_L(t)-Turn_R(t)|). Half-life is the first continuation step where absolute turn divergence is strictly below 0.05. Trajectory probes use four deterministic sampled brains per seed; the full odd self-gain census and every positive-gain-above-one pitchfork trial cover all genomes and all hidden pairs.

## Archived 10-Minute Cohorts

Rows summarize all AffinityBrain genomes in seeds 1-3. `odd pairs` is positive (w_{odd,self}>1) count / all diagonal odd hidden-pair coefficients; `|w|>1` also counts negative coefficients, which do not meet the supercritical pitchfork condition. `persist` is trials with both opposite perturbations above 0.05 at step 200, among positive-gain-above-one pairs. Probe values are sample means. Visual and plume cells show max turn divergence / integrated L1 divergence / half-life steps. Rank is the mean effective rank across the four sampled brains.

| Cohort | Seed | Brains | Odd pairs >1 | |w| >1 | Max w | Min w | Persist | Small visual | Large visual | Air plant | Air meat | Plume rank |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| curl on | 1 | 119 | 0 / 714 | 0 | 0.382237 | -0.496500 | 0 / 0 | 1.384784 / 0.685578 / 5.25 | 0.090939 / 0.045739 / 1.75 | 0 / 0 / 1 | 0.084794 / 0.079391 / 1 | 0 |
| curl on | 2 | 3493 | 76 / 20958 | 90 | 4.250862 | -3.367855 | 38 / 76 | 0.045735 / 0.024250 / 1.5 | 0.511459 / 0.257278 / 3.75 | 0 / 0 / 1 | 0.860815 / 0.904826 / 2.25 | 0 |
| curl on | 3 | 542 | 5 / 3252 | 6 | 3.612945 | -3.125131 | 4 / 5 | 0.526557 / 0.302520 / 4.25 | 1.108614 / 0.548422 / 6 | 0.041855 / 0.036714 / 1 | 0.002997 / 0.007424 / 1 | 0.25 |
| curl off | 1 | 145 | 0 / 870 | 2 | 0.700420 | -2.217334 | 0 / 0 | 1.268055 / 0.638864 / 6.5 | 0.581465 / 0.291682 / 3.75 | 0.109761 / 0.102102 / 1 | 0.027956 / 0.027345 / 1 | 0.5 |
| curl off | 2 | 3924 | 52 / 23544 | 69 | 3.269111 | -2.949339 | 14 / 52 | 0.140497 / 0.070725 / 2.5 | 0.175698 / 0.089742 / 4 | 0.127303 / 0.122255 / 1 | 0.110646 / 0.103256 / 1 | 0.25 |
| curl off | 3 | 3629 | 48 / 21774 | 77 | 3.197259 | -4.432766 | 13 / 48 | 0.598972 / 0.297680 / 3.75 | 0.054357 / 0.028156 / 1.5 | 0 / 0 / 1 | 0.404220 / 0.425456 / 1.75 | 0 |

Across the 71,112 pair coefficients, 181 are positive and greater than 1, and 69 of their trials remain above the persistence threshold in both directions. This directly demonstrates current evolved supercritical, persistent odd-mode states under zero external input in both curl-on and curl-off cohorts. It also demonstrates that positive supercritical self-gain does not guarantee persistence in a fully coupled network: 112 tested pair modes fall below the chosen finite-time threshold by step 200.

## Validation

All six seed commands completed with `python3 -B`. The largest cohort diagnostic, curl-off seed 2, completed in 4.14 seconds on this workspace. No C++ build, simulation executable, Lean tool, or existing file was changed.
