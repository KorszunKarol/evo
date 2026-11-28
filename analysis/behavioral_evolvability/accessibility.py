"""Finite-sample certificates for the full birth kernel and reduced exact recurrences."""
import itertools
import math

import numpy as np
from scipy.integrate import quad
from scipy.special import ndtr
from scipy.stats import beta

P, SIGMA, LAMBDA = .14, .35, .04
THRESHOLD = .52 + 1e-6
R = (1.35, 1.35, 1.30, 1.25)


def two_births(r):
    """Probability of ever crossing on one scalar, either sign, by second birth."""
    t = THRESHOLD / r
    h = t + LAMBDA
    p_first = 2 * P * ndtr(-h / SIGMA)
    # First attempt fails. Condition on its normal increment and add the
    # conditional chance of the next attempt crossing. Include the atom at zero.
    atom = 1 - P + P * (1 - 2 * ndtr(-LAMBDA / SIGMA))
    density = lambda z: math.exp(-.5 * (z / SIGMA) ** 2) / (SIGMA * math.sqrt(2 * math.pi))

    def future(z):
        y = z - LAMBDA
        return (ndtr((-h-y)/SIGMA) + ndtr((y-h)/SIGMA)) * density(z)

    return p_first, p_first + atom*p_first + 2*P*P*quad(future, LAMBDA, h)[0]


def one_coordinate_only(receptors, p=P, sd=SIGMA):
    probs = [2*p*ndtr(-(THRESHOLD/r+LAMBDA)/sd) for r in receptors]
    return sum(probs)*(1-p)**(len(receptors)-1)


def two_coordinates(a, b):
    """Conditional crossing with exactly these two Gaussian coordinates hit."""
    def cdf(y):
        if y <= -2.46:
            return 0.0
        if y > 2.46:
            return 1.0
        return ndtr((y + (LAMBDA if y > 0 else -LAMBDA))/SIGMA)

    def exceed(offset):
        return cdf((-THRESHOLD-offset)/b) + 1 - cdf((THRESHOLD-offset)/b)

    def integrand(z):
        density = math.exp(-.5*(z/SIGMA)**2)/(SIGMA*math.sqrt(2*math.pi))
        return density*(exceed(a*(z-LAMBDA))+exceed(-a*(z-LAMBDA)))

    cuts = sorted(v for v in (LAMBDA+THRESHOLD/a, LAMBDA+(2.46*b-THRESHOLD)/a,
                              LAMBDA+(2.46*b+THRESHOLD)/a) if LAMBDA < v < 2.5)
    return ((1-2*ndtr(-LAMBDA/SIGMA))*exceed(0)
            + quad(integrand, LAMBDA, 2.5, points=cuts)[0]
            + ndtr(-2.5/SIGMA)*(exceed(2.46*a)+exceed(-2.46*a)))


def tail_interval(count, n):
    # Exact binomial interval for a single estimand, marginal 95% coverage.
    return [0 if not count else beta.ppf(.025, count, n-count+1),
            1 if count == n else beta.ppf(.975, count+1, n-count)]


def sample_kernel(n=160000):
    # Co-mutating production coordinates affecting this single input/output row
    # at unit scales. Hidden genes, gains and bias cannot change edge existence.
    rng = np.random.default_rng(401731)
    pairs = list(itertools.combinations(range(4), 2))
    actions = ('Turn', 'Thrust', 'Eat', 'Attack', 'Brake0', 'BrakePhase1')
    source = np.zeros((n, 4))
    receptors = np.zeros((n, len(actions), 4))
    receptors[:, 0] = R
    for i, ch, amp in [(1, 1, 1.15), (2, 0, 1.32), (3, 3, 1.40), (5, 0, 1.25)]:
        receptors[:, i, ch] = amp
    curl = np.zeros((n, 6))
    theta = np.full(n, .52)
    counts = {}
    for generation in (1, 2):
        def move(x, p, sd, cap, decay):
            delta = rng.normal(0, sd, x.shape) * (rng.random(x.shape) < p)
            v = np.clip(x+delta, -cap, cap)
            return np.sign(v)*np.maximum(0, np.abs(v)-decay)
        source = move(source, P, SIGMA, 2.5, LAMBDA)
        receptors = move(receptors, P, SIGMA, 2.5, 0)
        curl = move(curl, P, .25, 2, LAMBDA)
        theta = np.clip(theta + rng.normal(0, .025, n)*(rng.random(n)<.06), .35, 1.4)
        eff = receptors.copy()
        for index, (i, j) in enumerate(pairs):
            eff[:, :, i] += curl[:, index, None] * receptors[:, :, j]
            eff[:, :, j] -= curl[:, index, None] * receptors[:, :, i]
        values = np.einsum('ij,ikj->ik', source, eff)
        evolved = np.abs(values) > theta[:,None] + 1e-6
        if generation == 1:
            first = evolved.copy()
        for j, name in enumerate(actions):
            if generation == 1:
                events = {'g1': evolved[:,j]}
            else:
                events = {'g2': evolved[:,j], 'ever2': (first|evolved)[:,j],
                          'both': (first&evolved)[:,j]}
            for label, mask in events.items():
                k = int(mask.sum())
                counts.setdefault(name, {})[label] = [k/n, *tail_interval(k, n)]
    return counts


def certificates():
    return {
        'scalar_ever_1_2': {str(r): two_births(r) for r in (1.15, 1.25, 1.32, 1.40, 1.35)},
        'turn_exactly_one_of_four': one_coordinate_only(R),
        'turn_exactly_two_of_four': sum(two_coordinates(a,b)*P**2*(1-P)**2
                                         for a,b in itertools.combinations(R,2)),
        'turn_exactly_one_tail': one_coordinate_only(R, .035, .70),
        'full_kernel': sample_kernel(),
    }


if __name__ == '__main__':
    import json
    print(json.dumps(certificates(), indent=2))
