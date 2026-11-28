"""Primal integer-soma witnesses and rational branch-and-bound over the feeding budget."""
from fractions import Fraction as F
from math import ceil, floor, sqrt


def docking(jaw, gut, share):
    full = min(jaw, gut)
    if full <= 0 or share <= 0:
        return 0
    matched = gut * share
    return full * (matched / (matched + full * (1-share)))


def jaw_per_kg(t, j, y):
    # t = kg^(-1/3), j is the jaw tissue fraction
    return max(0, 72 * t * (j - y * t / 1000))


def sufficient_share(jaw, gut, q):
    if q == 0:
        return 0
    if jaw < q or gut < q:
        return 2
    r = min(jaw, gut)
    return q * r / (gut * (r - q) + q * r)


YIELDS = (74, 124)
UNITS = 2**36


def score(t, j, g, targets):
    jaws = [jaw_per_kg(t, j, y) for y in YIELDS]
    gut = 72 * g
    if 0 in targets:
        i = 0 if targets[0] else 1
        return min(jaws[i], gut), float(i == 0)
    lo, hi = 0.0, 1.0
    for _ in range(25):
        a = (lo + hi) / 2
        if docking(jaws[0], gut, a) / targets[0] < docking(jaws[1], gut, 1-a) / targets[1]:
            lo = a
        else:
            hi = a
    a = (lo + hi) / 2
    return min(docking(c, gut, b)/q for c, b, q in zip(jaws, (a, 1-a), targets)), a


def search(budget, targets, max_t, min_grams):
    # Zoom a 2-D grid. Certification below is independent of the optimizer.
    best = (-1, 0, 0, 0)
    tl, th, jl, jh = .25, max_t, 0., budget
    for _ in range(5):
        ts, js = (th-tl)/24, (jh-jl)/24
        for v in range(25):
            t = tl + ts*v
            for u in range(25):
                j = jl + js*u
                val, share = score(t, j, budget-j, targets)
                best = max(best, (val, t, j, share))
        _, t, j, _ = best
        tl, th = max(.25, t-2*ts), min(max_t, t+2*ts)
        jl, jh = max(0., j-2*js), min(budget, j+2*js)
    _, t, j, _ = best
    if 0 in targets:
        y = YIELDS[0 if targets[0] else 1]
        t = min(max_t, max(.25, sqrt(1 + 1000*budget/y)-1))
    grams = max(min_grams, min(64000, round(1000/t**3)))
    # Re-optimize composition at the integer body size.
    t = (1000/grams)**(1/3)
    lo, hi = max(y*t/1000 for y, q in zip(YIELDS, targets) if q), budget
    for _ in range(60):
        left, right = (2*lo+hi)/3, (lo+2*hi)/3
        if score(t, left, budget-left, targets)[0] < score(t, right, budget-right, targets)[0]:
            lo = left
        else:
            hi = right
    j_num = floor((lo+hi)/2*UNITS)
    g_num = int(F(str(budget))*UNITS) - j_num
    j, g = F(j_num, UNITS), F(g_num, UNITS)
    _, a = score(t, float(j), float(g), targets)
    a = F(round(a*UNITS), UNITS)
    # Lower rate from an enclosing rational interval for the cube root.
    tlo, thi = F(floor(t*10**9)-1, 10**9), F(ceil(t*10**9)+1, 10**9)
    assert tlo**3 * grams <= 1000 <= thi**3 * grams
    lower = [docking(min(jaw_per_kg(tlo,j,y), jaw_per_kg(thi,j,y)), 72*g, b)
             for y, b in zip(YIELDS, (a, 1-a))]
    return (grams, j_num, g_num, int(a*UNITS)), lower


def exclude(budget, target, max_t):
    """Independent optimistic capacity bounds on closed boxes. Exact rational arithmetic."""
    stack = [(F(1,4), F(max_t), F(0), budget)]
    boxes = 0
    while stack:
        tl, th, jl, jh = stack.pop()
        boxes += 1
        d = 72*(budget-jl)
        required = 0
        for y, q in zip(YIELDS, target):
            if q:
                peak = min(th, max(tl, 500*jh/y))
                required += sufficient_share(jaw_per_kg(peak,jh,y), d, q)
        if required > 1:
            continue
        if boxes > 150000 or max(th-tl, jh-jl) < F(1, 10**7):
            raise AssertionError(f'unclosed certificate near {tuple(map(float, (tl,th,jl,jh)))}')
        if (th-tl) * budget > (jh-jl) * (max_t-F(1,4)):
            mid = (tl+th)/2
            stack.extend(((tl,mid,jl,jh),(mid,th,jl,jh)))
        else:
            mid = (jl+jh)/2
            stack.extend(((tl,th,jl,mid),(tl,th,mid,jh)))
    return boxes


def certificates():
    for label, budget, max_t, min_grams in (('adult/reference nonfeeding tissue', F(39,100), 2, 125),
                                            ('all soma, relaxed nonfeeding tissue', F(1), 10, 1)):
        print(label, '(witness = soma g, jaw/gut/fibre numerators over 2^36)')
        lower, upper = [], []
        funded = float(budget) if budget<1 else 255/256
        for i in range(2):
            unit = [int(k==i) for k in range(2)]
            w, values = search(funded, unit, max_t, min_grams)
            _, relaxed = search(float(budget), unit, max_t, min_grams)
            lb = F(floor(values[i]*1000),1000)
            ub = F(ceil(relaxed[i]*100),100) + F(1,100)
            query = [ub if k==i else F(0) for k in range(2)]
            boxes = exclude(budget, query, max_t)
            lower.append(lb)
            upper.append(ub)
            print(f'  Y={YIELDS[i]} [{float(lb):.3f},{float(ub):.3f}] g/kg/s {w} boxes={boxes}')
        w, rates = search(funded, list(map(float, upper)), max_t, min_grams)
        _, optimistic = search(float(budget), list(map(float, lower)), max_t, min_grams)
        joint_low = min(r/q for r,q in zip(rates, upper))
        joint_high = F(ceil(1000*min(r/q for r,q in zip(optimistic, lower)))+4,1000)
        boxes = exclude(budget, [joint_high*q for q in lower], max_t)
        print(f'  joint [{floor(10000*joint_low)/10000:.4f},{float(joint_high):.4f}] {w} boxes={boxes}')
