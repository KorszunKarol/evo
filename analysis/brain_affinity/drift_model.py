"""Selection-free drift of the AffinityBrain edge count under MutateAffinityBrain's L1 decay.

Mirrors sim/src/genetics/brain_affinity.cpp: founder genes, per-gene mutation (p=0.14, sigma=0.35),
clamp +-2.5, bilateral symmetry, CSR development W = soft_thresh(rx . tx, theta). Without selection
this is the upper bound on drift; it reproduces the measured Tier 2 creep (9 -> 336 -> 606 edges at
10 and 20 min) at ~13 and ~26 generations per lineage.
Usage: python3 analysis/brain_affinity/drift_model.py   (a few seconds)
"""
import numpy as np

N_IN, N_HP, N_OUT, DIM = 41, 6, 8, 8
HALF = DIM // 2
MID_ANTI = {7, 40}
LR_LEFT = [8, 12, 14, 16, 18, 20, 22, 24, 27, 29, 31, 33, 35, 37]
MID_SYM = [i for i in range(N_IN) if i not in MID_ANTI and i not in LR_LEFT and i - 1 not in LR_LEFT]
OUT_ANTI = {1}
P, SIG = 0.14, 0.35
REFL = np.array([1.0] * HALF + [-1.0] * HALF)


def founder(rng, L):
    in_tx = np.zeros((L, N_IN, DIM)); out_rx = np.zeros((L, N_OUT, DIM))
    in_tx[:, 10, 0] = 1.32; out_rx[:, 3, 0] = 1.32
    in_tx[:, 0, 1] = -0.35; out_rx[:, 0, 1] = 1.10
    in_tx[:, 8, 4] = -1.35; out_rx[:, 1, 4] = 1.35
    out_rx[:, 1, 5] = 1.30; out_rx[:, 1, 6] = 1.25
    in_tx[:, 0:6, :HALF] += rng.normal(0, 0.14, (L, 6, HALF))
    hid_tx = rng.normal(0, 0.2, (L, N_HP, DIM)); hid_rx = rng.normal(0, 0.2, (L, N_HP, DIM))
    theta = np.full(L, 0.52)
    return [in_tx, hid_tx, hid_rx, out_rx, theta]


def masks():
    m_in = np.zeros((N_IN, DIM), bool)
    for i in MID_SYM: m_in[i, :HALF] = True
    for i in MID_ANTI: m_in[i, HALF:] = True
    for i in LR_LEFT: m_in[i, :] = True
    m_out = np.zeros((N_OUT, DIM), bool)
    for o in range(N_OUT):
        if o in OUT_ANTI: m_out[o, HALF:] = True
        else: m_out[o, :HALF] = True
    return m_in, m_out


M_IN, M_OUT = masks()


def shrink(x, lam):
    return np.sign(x) * np.maximum(0.0, np.abs(x) - lam)


def mutate(g, rng, lams):
    """lams: decay per generation for (in_tx, hid_tx, hid_rx, out_rx)."""
    in_tx, hid_tx, hid_rx, out_rx, theta = g
    L = theta.shape[0]
    for arr, mask, lam in ((in_tx, M_IN, lams[0]), (hid_tx, None, lams[1]), (hid_rx, None, lams[2]),
                           (out_rx, M_OUT, lams[3])):
        hit = rng.random(arr.shape) < P
        if mask is not None: hit &= mask
        arr += np.where(hit, rng.normal(0, SIG, arr.shape), 0.0)
        if lam > 0: arr[:] = shrink(arr, lam)
        np.clip(arr, -2.5, 2.5, out=arr)
    t_hit = rng.random(L) < 0.06
    theta += np.where(t_hit, rng.normal(0, 0.025, L), 0)
    np.clip(theta, 0.35, 1.4, out=theta)


def edges(g):
    in_tx, hid_tx, hid_rx, out_rx, theta = g
    in_full = in_tx.copy()
    for i in LR_LEFT: in_full[:, i + 1] = in_tx[:, i] * REFL
    hl = hid_tx; hr = hid_tx * REFL
    tx = np.concatenate([in_full, np.stack([hl, hr], 2).reshape(-1, 2 * N_HP, DIM), np.zeros((theta.size, N_OUT, DIM))], 1)
    rx = np.concatenate([np.stack([hid_rx, hid_rx * REFL], 2).reshape(-1, 2 * N_HP, DIM), out_rx], 1)
    raw = np.einsum('ljc,lic->lji', rx, tx)
    raw[:, 2 * N_HP:, N_IN + 2 * N_HP:] = 0  # output sources excluded for output rows (and are zero anyway)
    e = (np.abs(raw) - theta[:, None, None]) > 1e-6
    return e.sum((1, 2))


def run(lams, gens, L=400, seed=1):
    """Mean edge count at each generation in gens, and the mean Turn channel-5 receptor at G26."""
    rng = np.random.default_rng(seed)
    g = founder(rng, L)
    out = {0: edges(g).mean()}
    turn5 = None
    for t in range(1, max(gens) + 1):
        mutate(g, rng, lams)
        if t in gens: out[t] = edges(g).mean()
        if t == 26: turn5 = g[3][:, 1, 5].mean()
    return out, turn5


if __name__ == '__main__':
    gens = [13, 26, 60, 200]
    variants = [("no decay (2706568)", (0, 0, 0, 0)), ("all four 0.02", (.02,) * 4), ("all four 0.03", (.03,) * 4),
                ("out_rx exempt 0.03", (.03, .03, .03, 0)), ("out_rx exempt 0.04 (chosen)", (.04, .04, .04, 0)),
                ("ligands only 0.05", (.05, .05, 0, 0))]
    for name, lams in variants:
        r, turn5 = run(lams, gens)
        print(f"{name:28s} " + " ".join(f"G{k}:{v:6.1f}" for k, v in r.items()) + f"  turn_rx5@G26 {turn5:.2f}")
