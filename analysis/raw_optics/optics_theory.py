"""Adversarial numerical checks for the two-tap receptor and coating game."""
import numpy as np


def check():
    axis = np.linspace(0, 1, 1001)
    p, q = axis[:, None], axis[None, :]
    red, blue = 1 - (1-p)**2, 1 - p**2
    detection = red*q**2 + blue*(1-q)**2

    # Prey change rows to minimize a packet, eyes change columns to maximize it.
    regret = np.maximum(detection-detection.min(axis=0), detection.max(axis=1, keepdims=True)-detection)
    best = np.unravel_index(regret.argmin(), regret.shape)
    coarse = np.linspace(0, 1, 81)
    prey, eye = coarse[:, None], coarse[None, :]
    coarse_min = np.inf
    for pattern in np.linspace(0, 1, 21):
        extra = (pattern*np.minimum(prey, 1-prey))**2
        score = eye**2*(1-(1-prey)**2+extra) + (1-eye)**2*(1-prey**2+extra)
        # Pattern cannot improve the prey's best response; the minimum stays at an endpoint.
        lower = np.minimum(eye**2,(1-eye)**2)
        regret3 = np.maximum(score-lower, score.max(axis=1, keepdims=True)-score)
        coarse_min = min(coarse_min, regret3.min())

    pure_escape = detection.max(axis=1).min()
    pure_eye = detection.min(axis=0).max()
    mixed_prey = (.5*detection[0]+.5*detection[-1]).max()
    mixed_eye = (.5*detection[:,0]+.5*detection[:,-1]).min()
    free = 1-(1-red)*(1-blue)
    # In the linear single-tap alternative, neither player can improve against the midpoint.
    naive = p*q + (1-p)*(1-q)
    midpoint = len(axis)//2
    assert np.allclose(naive[midpoint,:], .5) and np.allclose(naive[:,midpoint], .5)
    # Relax the coating sum: independently vary both excess reflectances across a material grid.
    levels = np.linspace(0, 1, 101)
    contrasts = 1-(1-levels)**2
    worst_eye = np.maximum(contrasts[:,None], contrasts[None,:])
    darkest = np.unravel_index(worst_eye.argmin(), worst_eye.shape)
    uncoated = worst_eye[darkest]
    assert darkest == (0,0) and uncoated == 0
    # Compare the proposed shader's area average with dense samples of the visible stripe pattern.
    pixel_phase = np.linspace(-.37, 1.49, 39)[:, None]
    radius = np.array([.003, .091, .44, 1.07, 5.21])
    primitive = lambda t: np.minimum(t % 1., 1.-(t % 1.))
    stripe = (primitive(pixel_phase+radius)-primitive(pixel_phase-radius))/(2*radius)
    samples = (np.arange(4096)+.5)/4096*2-1
    phases = pixel_phase[:,:,None]+radius[None,:,None]*samples
    reference = np.where(phases % 1 < .5, 1., -1.).mean(axis=-1)
    assert np.max(np.abs(stripe-reference)) < .003
    print("linear midpoint regret 0; unrestricted coating optimum", darkest,
          "shader stripe quadrature max error", round(np.max(np.abs(stripe-reference)),6))
    low, high = .18, .70
    green_loss = .5*((axis-low)**2+(axis-high)**2)
    # For a grazing stroke, h is the chance of reaching a full leaf every round.
    direct_gain = min(180,260)*85//100
    scrape_gain = 22*85//100
    gated_blind = .065*direct_gain + .935*scrape_gain
    h_broad = 53/(scrape_gain+(.065+.925*.78)*(direct_gain-scrape_gain))
    h_blind_open = 53/direct_gain

    assert abs(mixed_eye-.5) < 1e-12 and abs(mixed_prey-.5) < 1e-12
    assert abs(pure_escape-.75) < 1e-12 and abs(pure_eye-.25) < 1e-12
    assert regret[best] > .12 and coarse_min > .12
    assert abs(free.min()-.9375) < 1e-12 and abs(green_loss.min()-.0676) < 1e-12
    assert gated_blind < 53 < direct_gain
    print("theory: pure min-max/max-min %.4f/%.4f, mixed bounds %.4f/%.4f, "
          "minimum pure regret %.6f at p=%.3f q=%.3f; pattern search %.6f"
          % (pure_escape, pure_eye, mixed_prey, mixed_eye, regret[best],
             axis[best[0]], axis[best[1]], coarse_min))
    print("theory: free-eye minimum packet %.4f, no-coating local minimum %.1f, "
          "single-hue MSE %.4f; gate-blind maximum intake %.3f < cost 53; "
          "isolated h threshold broad-eye %.4f, blind open-mouth %.4f"
          % (free.min(), uncoated, green_loss.min(), gated_blind, h_broad, h_blind_open))


if __name__ == "__main__":
    check()
