# A density bound and a last-prey counterexample

All areas are planar Lebesgue areas. $H$ denotes mean head count at renewal, $H_0$ the initial integer census in a closed hunt, and $K(T)$ the number of distinct eligible prey killed by time $T$. Dividing a head count by $A$ gives a density. Each result below states its assumptions. Calculations inside its proof are deductions. The external mathematical facts used are identified where they enter. [Model and source lines](FORMULATION.md)

## 1. A low census does not protect the last prey

**Theorem 1 (closed hunt).** There exist a full-reserve hunter, one initially healthy adult prey, a local policy, and admissible paths on the reference square such that the hunter kills the prey in less than three seconds, using no income. For each $1\le H_0\le P\le50$, there is a configuration of $P$ hunters and $H_0$ prey in which all the prey die within that time.

**Assumptions.** Use the stationary, flat, unobstructed contact model. The prey stays on a visible ray inside attack and feeding reach, with no births or health repair. Allow both animals to remain still. Pair 1 in the archived arena gives the hunter $C=440.57$ EU, $b<0.098$ EU/s, power 58.99248, cooldown 0.7006312 s and the victim 40 HP with damage factor 1. Use unit damage and cooldown tuning. At rest only basal is charged in this example. [Body measurements](../../../analysis/predation_arena2/runs/C2_k1_p1_d4_w1/summary.jsonl)

**Proof.** Start with a ready timer. One basal tick opens reserve room. Request attack whenever the prey is visible, keeping eat off. Each valid hit deals $58.99248(0.20)>11.79$ HP. Four hits suffice. From the first hit to the fourth there are three gaps of $\lceil60(0.7006312)\rceil=43$ ticks. Even allowing one tick to open room and three further ticks for decision freshness, $133/60<2.22$ s elapse and less than 0.22 EU is spent. A current valid attack decision each hit is admissible under the policy definition. The victim can start with 40 EU of reserve and survive its own basal draw for this interval. For several pairs choose distinct interior grid sites, 20 m apart on an 8 by 8 grid, with each target on its own hunter's forward ray at a small positive distance. The other hunters can abstain. The same local policy works at every occupied site. ∎

**Corollary (the 43-prey example).** For every $P=10,\ldots,50$ the closed point-prey model admits extinction of all 43 prey in under 14 s. Give each of ten hunters a group of four or five prey on a clear ray. Choose distinct distances within reach, with the nearest living target visible. This construction uses the absence of a minimum spacing between prey centres in the model. Once the front prey dies, the next is exposed before the 43-tick cooldown expires. Keep eat off throughout. The busiest hunter delivers 20 hits, taking at most $(4+19\cdot43)/60<14$ s from full reserve and spending less than 1.38 EU. Even a prey at the rear with a 40 EU reserve can wait out that hunt. Surplus hunters can abstain. This is a possible initial arrangement, without any claim about the likelihood of such clustering. ∎

**Proposition (what a long-run density would mean).** For every finite, closed prey cohort with total usable meal stock at death bounded by $W<\infty$, no outside income, and a hunter spending at least $b>0$ per second, indefinite energy balance is impossible. Conversely, when only the global live census and physical limits constrain a renewable supply, an age-free hunter can cover its upkeep with at most one live prey anywhere on the map at a time.

**Proof.** In the closed case, cumulative credited income is at most $W$. Maintaining the hunter for $T$ seconds requires at least $bT$ apart from a possible terminal tick. Taking $T>(C+W)/b+\Delta$ exhausts the funding. This holds even if every prey is caught.

For the renewable example use the same hunter. Supply one visible stationary adult every 60 s, in the same place with sufficient reserve to leave a 30 EU carcass when killed. Each supply is exogenous. Keep attack on and request carcass feeding as soon as stock is present. Kill the first prey as above. Allow one more tick for its carcass to become available. Each subsequent 60 s cycle admits the same four hit times since each previous cooldown has expired, and completed basal ticks always open room. A full-reserve check precedes carcass feeding, which in turn precedes basal. Consequently the check on the following tick finds room. A fresh corpse is available within three seconds of supply, and fresh corpse availability can be scheduled exactly 60 s apart. There is never a second live prey alongside the first.

Here is a reserve check including delayed collection, room and decay. The initial deficit at first carcass access is under 0.30 EU. The hunter has $c>0.74$ and $f\ge2(0.55)=1.10$ raw EU/s at unit feeding scale. While a corpse remains after decay and discard, it contains at least 0.5 EU, more than $1.10\Delta$. If the eater has room, it can take at least $\min(0.74(1.10)\Delta,\mathrm{room})$ net EU. Enough such ticks restore full reserve just before basal in under a second. On subsequent ticks the room to fill is $b\Delta$. To see that there is always food, from one fresh corpse to the next the total raw withdrawal from *all* corpses is at most $(0.30+61b)/0.74<8.5$ EU. This follows by summing the reserve balance up to any prefix and using capacity $C$. In the first cycle the 0.30 covers the initial deficit. Thereafter the deficit at a cycle boundary is at most $b\Delta$. Even charging the whole withdrawal to the newest corpse, its stock after decay for 61 s is at least $30\,2^{-61/120}-8.5>12$ EU. It therefore survives every discard check in the cycle. This argument works for the code's nearest-carcass choice at tied positions. Induction supplies the required reserve and food bounds for all cycles. Bounded reserve change divided by $T$ tends to zero, so credited intake per second converges to basal expenditure. ∎

The second construction shows exactly what fails when placement and recruitment are unspecified. Its arrivals and indefinite lifespan are assumptions of an energy model. The first construction requires neither. In the finite map a threshold of at most one head count protects only the empty integer census. Existing carrion can even fund a feeding tick at census zero.

## 2. How many prey can a path reach?

**Lemma (polyline neighbourhood).** For every finite planar polyline of length $L$, including a single vertex, and every $s\ge0$, the closed $s$-neighbourhood has area at most $\pi s^2+2sL$.

**Proof.** The initial disc has area $\pi s^2$. Translate and rotate a segment of length $\ell$ onto $[0,\ell]$ on the horizontal axis. At height $|y|\le s$ put $d=\sqrt{s^2-y^2}$. The capsule slice is $[-d,\ell+d]$ and the starting disc slice is $[-d,d]$. Their difference has length $\ell$. Integrating these slices gives $2s\ell$ by Tonelli's theorem for nonnegative functions. The previous union already contains the starting disc of the next segment. Induction proves the bound through turns, retracings and self-intersections. A segment of length zero adds nothing, and finitely many segments have zero planar area at $s=0$. Clipping to a square or projecting a lifted tube to a flat torus can only decrease its area, by intersection or by decomposing into fundamental squares and taking their union. ∎

**Theorem 2a (full information and moving prey).** For every closed hunt without prey births, suppose every radius-$a$ disc at every instant contains at most $M_a$ live prey, where $a>r_a$. Every path of length $L$ over $T$ seconds obeys
$$
K(T)\ \le\ M_a\,\max\!\left(1,\left\lceil\frac{L+V_HT}{a-r_a}\right\rceil\right).
$$
For several hunters sum their bounds on their respective active intervals and cap the sum at $H_0$.

**Proof.** Partition the continuous hunt by increments of $a-r_a$ of cumulative hunter path length plus $V_H$ times elapsed time. Use half-open blocks and include the final endpoint in the final block. A victim killed in a block was alive at its start (count live prey immediately before boundary-time kills). At the start its distance to the hunter's starting point is at most the victim's subsequent travel plus $r_a$ at the hit plus the hunter's travel. This sum is at most $a$. Thus each block charges at most $M_a$ distinct victims. Zero total travel needs just one block. The triangle inequality works for every label and every information source. Concentrating all prey in reach gives $M_a=H_0$ even with tiny global density. An atomic counting measure cannot obey a finite bound of the form “density times area” on every set containing a prey point. ∎

**Theorem 2b (full information and uniformly placed stationary prey).** Fix a starting point independently of $n$ independent uniform prey in a square of area $A$. For every length budget $L\ge0$, radius $r\ge0$ and $1\le k\le n$, let $K_{\max}$ be the greatest number of distinct prey any path starting there can contact within radius $r$. The planner may first inspect the entire configuration. Then
$$
\Pr(K_{\max}\ge k)\le
\min\left\{1,\left[\frac{\pi e^2}{2}\frac nA
                 \left(\frac Lk+2r\right)^2\right]^k\right\}.
$$

**Proof.** If a path can contact $k$ prey, order the first contacts of those labels, breaking ties arbitrarily. Summing the distances from the start $x_0$ through their successive centres $x_1,\ldots,x_k$ gives a length $S\le L+(2k-1)r\le L+2kr$ by the triangle inequality. For $\theta>0$, the indicator of this event for a prescribed ordering is bounded by $\exp(\theta(L+2kr)-\theta S)$. Integrate over the $k$ independent centres with density $A^{-k}$. For each successive integration from the last centre backwards we can extend the domain to the entire plane. Polar integration gives $\int e^{-\theta|y|}\,dy=2\pi/\theta^2$. A union bound over at most $n^k$ ordered distinct label tuples gives $e^{\theta(L+2kr)}(2\pi n/(A\theta^2))^k$. Choose $\theta=2k/(L+2kr)$ when $L+2kr>0$. If $L=r=0$, the probability of any centre at the fixed start is zero. Measurability also follows by taking a finite union over orders and minimizing the length through the corresponding closed contact discs in the compact square. ∎

For $r\sqrt{n/A}$ small, this bound has a tail decaying exponentially once $k$ exceeds a sufficiently large multiple of $L\sqrt{n/A}$ (and $k\ge1$). It explains why an informed path through static points cannot simply be assigned the expected count of a fixed thin tube. The result is a finite-horizon upper bound, with no claim about attaining that rate.

## 3. Adaptive discovery with moving prey

**Theorem 3.** Fix $A,\tau,s>0$, $H\ge0$, speed caps and a displacement-mark law as in the formulation. For each admissible policy in the renewal model, let $D_N$ be its count of distinct labels first disclosed in the first $N$ epochs, $T=N\tau$, and $L_T$ its realized path length. The cumulative conditional mean of the first-disclosure counts, denoted by $\Lambda_N$, satisfies pathwise
$$
\Lambda_N \le \frac HA\,T Q(L_T/T),\qquad
Q(v)=\min\{A/\tau,\ \pi s^2/\tau+2s(v+V_H)\}.
$$
In particular $\mathbb E K(T)\le\mathbb E D_N=\mathbb E\Lambda_N\le (H/A)TQ(\mathbb E L_T/T)$. For each fixed policy, almost surely $\limsup_N (D_N-\Lambda_N)/T\le0$.

**Assumptions used.** The independent Poisson samples live on the space of *initial offsets and entire exogenous displacement tracks*. Prey cannot send information or affect the hunter before its inspection first covers their location. The policy seed is independent. The count $H$ is an intensity parameter. Conditioning a batch on a fixed count would change its posterior.

**Proof of conditional means.** Write $d=\sqrt A$ and use the flat torus of side $2d$. One batch is a Poisson random measure of intensity
$$
\mu(dx,dz)=\frac H{4A}\,dx\,\nu(dz),
$$
where $\nu$ is the probability law of a displacement mark. A mark is a finite vector of tick displacements with linear interpolation (subdivision also works). Thus the mark and history spaces are standard Borel. The physical position is $\operatorname{fold}(x+z(t))$, where each coordinate folds the period $2d$ onto $[0,d]$. At inspection $j$ the hunter's position $p_j$ is already determined by its seed and past disclosures. The measurable set inspected is
$$
B_j=\{(x,z):|\operatorname{fold}(x+z(t_j))-p_j|\le s\}.
$$

Let $U$ be the union of previous inspected sets in this epoch. Conditional on the past, the residual measure on $U^c$ has Poisson law with intensity $\mu$ restricted to $U^c$. This holds initially by batch independence. For the induction, fix a history. Its next set $B_j$ is now fixed. Independent restrictions of a Poisson measure to disjoint sets give a Poisson count of new points with mean $\mu(B_j\setminus U)$, independent of the residual measure outside $U\cup B_j$. Revealing the full new points preserves that residual conditional law. Integrating this conditional kernel over histories proves the induction for adaptive sets. Kills remove only disclosed labels, so they do not change the unseen restriction. Thus $\Lambda_N$ is the sum over epochs of $\mu(\bigcup_j B_j)$ on the realized sequence of queries, and $\mathbb E D_N=\mathbb E\Lambda_N$. The independent-restrictions property and Poisson moment generating function used below are standard Poisson process facts. [Last & Penrose, *Lectures on the Poisson Process*, Chapters 3 and 5](https://doi.org/10.1017/9781316104477)

**Proof of the area estimate.** Fix a realized hunter path of length $L$ in an epoch and temporarily fix $z$. The preimage on the doubled torus of an observed disc consists of a union of radius-$s$ torus discs about the four sign choices $(\pm p_{j,x},\pm p_{j,y})-z(t_j)$. Indeed the minimum over signs and period translations gives the coordinatewise reflected distance, and the two minimizing signs can be chosen independently. For each sign choice the centres lie on a projected relative polyline of length at most $L+V_H\tau$. The tube lemma bounds its area by $\pi s^2+2s(L+V_H\tau)$. Summing four copies and capping at total torus area $4A$ gives, after integration over $z$,
$$
\mu\left(\bigcup_j B_j\right)
 \le \frac HA\min\{A,\pi s^2+2s(L+V_H\tau)\}.
$$
This argument is pointwise in the realized queries. The mark integration is against the intensity measure after the conditional-mean calculation. It does not assume the finished path is independent of the prey. Summing the epoch bounds gives the stated pathwise bound, since a sum of minima is at most either sum. Applying the same inequality under expectation gives the claimed expected bound. Every kill involved a disclosure because $s\ge r_a$.

**Proof at long times.** At each inspection the new count is conditionally Poisson with its predictable mean. The conditional exponential moment therefore gives
$\mathbb E\exp(\theta D_N-(e^\theta-1)\Lambda_N)=1$ for each $\theta>0$, by iterated conditioning over all queries. In particular $\Lambda_N\le NH$. For any $\epsilon>0$ choose $\theta>0$ small enough that $(e^\theta-1-\theta)H/\tau\le\theta\epsilon/2$. Markov's inequality bounds $\Pr(D_N-\Lambda_N\ge\epsilon T)$ by $\exp(-\theta\epsilon T/2)$. This is summable in $N$. The first Borel–Cantelli lemma and positive rational $\epsilon\downarrow0$ prove the almost-sure assertion. The null set may depend on the policy. ∎

## 4. The break-even threshold over the reals

**Theorem 4.** For every body and renewal model of Theorem 3 with $b,w,g,\delta>0$, let $Y(T)$ be cumulative credited income and $U(T)$ the cost of continuing to operate for $T=N\tau$. For every admissible policy,
$$
\limsup_{N\to\infty}\frac{Y(T)-U(T)}{T}\le F(H)
\quad\text{almost surely}.
$$
The same upper bound holds for the limsup of expected net energy per second. If $S=\{v\in[0,V_P]:u(v)\le\min(w/\delta,g)\}$ is nonempty, the real threshold is attained and equals
$$
H_{\rm cert}=\frac A w\min_{v\in S}\frac{u(v)}{Q(v)}>0 .
$$
In that case $F(H)<0$ precisely when $0\le H<H_{\rm cert}$. If $S$ is empty, there is an energy deficit at every abundance and we write $H_{\rm cert}=+\infty$. Increasing $R$, $r_a$ or $w$ with other inputs fixed can only decrease this threshold. It need not change strictly.

**Proof of the energy bound.** Each victim's total contribution is at most $w$ and each bite contributes at most $g\Delta$. Spacing between single-target hits permits at most $1+T/\delta$ hits, even with initially wounded prey. Hence
$$
Y(T)\le\min\{wD_N,\ w(1+T/\delta),\ gT\}.
$$
An alternative convention that includes both endpoint feeding ticks adds at most $g\Delta$. An initial finite stock adds only a constant. Write $\bar v=L_T/T$. For $p\ge0$ the function $p[1+3(p-1)_+^2]$ is linear up to 1, has matching first derivatives there and second derivative $18p-12$ above 1. Thus $u$ is convex. Jensen's inequality on the tick lengths gives $U(T)\ge T u(\bar v)$ under the stated cost hypothesis. Theorem 3 gives $D_N/T\le(H/A)Q(\bar v)+o(1)$ almost surely in the upper-bound sense. Substitution and maximization over $\bar v\in[0,V_P]$ give the result even if $\bar v$ never converges. For the expectation version, take expectation in each of the three income bounds and apply Theorem 3 and Jensen to expected cost at speed $\mathbb E L_T/T$.

**Proof of existence and monotonicity.** The speed interval is compact, $Q$ is continuous and strictly positive, and $u$ is continuous and at least $b$. Thus the maximum defining $F$ is attained by the extreme value theorem. A nonnegative value at speed $v$ requires and suffices that $v\in S$ and $H\ge Au(v)/(wQ(v))$. The closed subset $S$ is compact. If nonempty it has a minimizing speed, and the union of its feasible half-lines is exactly $[H_{\rm cert},\infty)$. In particular $H_{\rm cert}\ge b\tau/w>0$, the cost of surviving until a fresh supply even if every offered prey is collected. If $S$ is empty, even the maximal service income cannot fund any speed. Enlarging either radius increases $s$ weakly and never decreases $Q$ at any speed. Increasing $w$ enlarges $S$ and reduces the ratio at each former feasible speed. These arguments include saturation and the case $R\ge r_a$, where reach drops out of this discovery bound. For a specified family of bodies, taking the infimum of their certificates gives a common lower bound. Two example bodies do not identify that infimum over evolution. ∎

**Computing the minimum.** Feasible speeds form an interval starting at zero because $u$ is increasing. Once $Q=A/\tau$, additional speed only increases the numerator. Before saturation, $Q=2s(v+d)$ with $d=V_H+\pi s/(2\tau)$. The derivative of $u/(v+d)$ has the sign of $(v+d)u'(v)-u(v)$. This expression is constant below cruise and increasing above cruise, by convexity. Endpoints, saturation and the one derivative crossing suffice for the minimum. An optimizer at $v=0$ means that allowing prey to pass an ambusher already makes the *upper bound* large.

**Finite reserves under stochastic renewal (proved).** A nonnegative $F$ permits a nonnegative upper bound on mean energy balance. It does not construct a policy that earns that amount. In fact, if indefinite survival of a finite-reserve individual is required, every finite $H$ in this particular Poisson model admits arbitrarily long food gaps almost surely. Assume raw stock per corpse is bounded by $B<\infty$ and keep the positive decay and discard rules. Choose an integer $m$ such that $m\tau$ exceeds the time for a corpse of size $B$ to decay below the discard threshold, plus $C/b$ and three ticks. The decay portion can be taken greater than $\max(0,120\log_2(B/0.5))$ seconds for $B>0$. Each disjoint block of $m$ epochs has probability $e^{-mH}>0$ of containing zero arrivals, independently of the other blocks. The probability of avoiding such a block in the first $k$ trials is $(1-e^{-mH})^k\to0$. The old live prey leave at the first boundary of an empty block. Old carcasses vanish within the decay allowance. Even a full reserve then runs out before the block ends. Accordingly there is no finite almost-sure *survival* threshold in this supply model. All $H_{\rm cert}$ values concern the energetic necessary condition above. The closed-hunt counterexample answers the extinction-order question without that distinction.

## 5. Kills affordable from full reserves

**Theorem 5 (transient, pathwise).** Fix any initial cohort of $P\ge1$ hunters with no hunter recruitment, any horizon or stopping time, any cooperating policies and any prey paths. Assume predator $i$ has initial usable reserve $C_i$, upkeep at least $b_i>0$ per active second, and hit spacing at least $\delta_i>0$. Debit each tick that the predator survives to hunt on the next tick. Suppose $X$ bounds additive income from all sources other than the $K$ counted victims. Count the total credit from any one victim across *all* eaters at most once, bounded by $w$. Define $N_i$ as the number of consecutive hunting phases from the start to the horizon or predator $i$'s earlier death, including ticks spent waiting, and $T_i=(N_i-1)_+\Delta$. If each death needs at least $h$ hits during the horizon, then
$$
\sum_i b_i T_i\le \sum_i C_i+X+wK,\qquad
hK\le\sum_{i:N_i>0}\big(1+\lfloor T_i/\delta_i\rfloor\big).
$$

**Proof.** Before its last active tick each hunter has survived the preceding basal payments. Summing reserve balances bounds the sum of those payments by initial reserves and credited income. Losses, overflow and uneaten or decayed food only lower that available amount. The last tick might have an unpaid debit at death, which explains the $N_i-1$ convention. If $a_i\ge1$ hits occurred their first and last are separated by at least $(a_i-1)\delta_i$ over at most $T_i$. Sum this hit bound. At least one hit is required per lethal attack. If victims start healthy, exclusively take hunter damage, and each hit deals at most $d$ HP, we can use $h=\lceil\mathrm{HP}_{\min}/d\rceil$. Pool hits from every hunter, including assists. Prior wounds and other damage can reduce the valid $h$ to one. Independent additional bounds are the number of reachable labels and total carcass credit $\le\sum_i g_i N_i\Delta$ for feeding caps $g_i$. Attack and feeding times can overlap, so both constraints apply individually. ∎

**Corollaries (proved).** Put $E=\sum_i C_i+X$ and $a=\min_i b_i\delta_i$. The two inequalities imply $hK\le P+(E+wK)/a$. If $ah>w$, then
$$
K\le \left\lfloor\frac{aP+E}{ah-w}\right\rfloor .
$$
At $ah\le w$ the same rearrangement gives no upper limit. Even then a closed cohort gives a finite bound. For identical hunters, a lifetime or analysis ceiling $T_i\le T_{\max}$, no births, and stock $wH_0$, define
$$
D=\min\{PT_{\max},(PC+X+wH_0)/b\},\quad
J=\min\{P(1+\lfloor T_{\max}/\delta\rfloor),\ P+\lfloor D/\delta\rfloor\}.
$$
Substitute $K\le H_0$ in the energy inequality to bound hunter-seconds by $D$. Taking the smaller of the summed individual and aggregate hit budgets gives $K\le\min\{H_0,\lfloor J/h\rfloor\}$. Heterogeneous victims can replace $wK$ by the sum of the $K$ largest individual meal caps. In particular $C/b$ is a no-income horizon. Meals can finance later kills and a hungry hunter can kill before receiving its first meal.

The encounter theorem can also sharpen the transient if local data exist. With no births, each kill must involve a prey initially within $r_i+(V_{P,i}+V_H)T_i$ of some hunter's first position, by the triangle inequality. Count distinct eligible labels in the union of these discs or apply Theorem 2a over each active interval. These restrictions do not require an adapted-path probability bound at a random death time. The renewal mean $H$ alone supplies none of the initial locations.

**Regrowth and the numerical decision.** At time $T$ the exact live count is $H_0+B(T)-D_{\rm other}(T)-K(T)$ for births $B$ and non-predation deaths $D_{\rm other}$ in the counted population (assuming no migration or change of eligibility, or booking them as entries and exits). A strictly smaller kill cap than $H_0+B-D_{\rm other}$ excludes extinction at that time. A guarantee over an interval needs this inequality at every possible extinction time. A fitted average growth rate supplies no minimum realized birth count. With $H_0=43$, $P=10,20,30,40,50$ and $T_{\max}=900$ s, the budget permits all 43 removals for both bodies at reserves 200–640 EU, even using their matching healthy hit requirements. With 1,800 healthy pair-3 victims, ten small hunters with $\delta=43/60$ s and $h=9$ permit at most $\lfloor 10(1+\lfloor 900\cdot60/43\rfloor)/9\rfloor=1395$. At least 405 survive predation by this cohort under these assumptions. The construction in §1 establishes possibility of extinction for the 43-prey example. [Reproducible calculation](numbers.py)

**Scope of formalization.** At an 8 m detection radius the paid-body certificates are 0.125–0.164 animals on the entire reference map. They give no protection for a handful of herbivores, and Theorem 1 supplies a counterexample using only one. This meets the prompt's explicit stopping condition before Lean work. The geometry, probability and threshold arguments above are paper proofs.
