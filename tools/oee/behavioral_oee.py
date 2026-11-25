"""Astra's 3-Coordinate Bloat-Proof, Cycling-Proof Offline OEE Metric (tools/oee/behavioral_oee.py).

Implements the three orthogonal open-endedness statistics derived with GPT-6.2 Astra
(combining Cogentic VC-compression cells arXiv:2611.25011 + convex-hull archive novelty +
Hodge cyclic-residual decomposition & LP security value for cross-play):

  1. Ecological Differentiation:
       D_t = I(C; Z | E) - E_null[I(C; Z | E)]
     Conditional mutual information between behavioral cell C and realized ecological outcome Z
     given environment E, minus within-environment permutation null.
  2. Archive Convex-Hull Expansion (Bloat- & Mixture-Proof Novelty):
       n_c = min_{q in Delta(A_{<t})} ||v_c - sum_a q_a v_a||_inf
       N_t = sum_c p_t(c) * max(0, n_c - delta)
     Exact small LP (zero for any convex mixture of past specialists; positive margin only
     outside the historical behavioral hull!).
  3. Cycling vs. Directional Arms-Race Advance:
       M_ij = u_i - u_j + R_ij   (least-squares Hodge decomposition, sum u_i = 0)
       cyclic_residual = ||R||_F^2 / ||M||_F^2
       security_value  = max_p min_q p^T M_{curr, arch} q  (exact LP with primal-dual check)

Includes Astra's 60-second known-answer self-test suite:
  - Neutral encoding duplication invariance (exact N_t = 0, identical D_t)
  - Exact balanced RPS after archive entry (N_t = 0, cyclic_residual = 1.0, V_t = 0.0)
  - Orthogonal novel specialist (0,0,1) vs archive {(1,0,0),(0,1,0)} (exact margin = 1.0)
"""
from __future__ import annotations

from typing import Dict, List, Optional, Sequence, Tuple
import numpy as np
from scipy.optimize import linprog


def conditional_mutual_information(
    cells: np.ndarray,
    outcomes: np.ndarray,
    envs: np.ndarray,
    weights: Optional[np.ndarray] = None,
) -> float:
    """Compute I(C; Z | E) in bits using empirical joint frequencies."""
    n = len(cells)
    w = np.ones(n, dtype=np.float64) if weights is None else np.asarray(weights, dtype=np.float64)
    w_tot = float(np.sum(w))
    if w_tot <= 0.0:
        return 0.0

    mi = 0.0
    for e in np.unique(envs):
        mask = envs == e
        we = w[mask]
        pe = float(np.sum(we)) / w_tot
        if pe <= 0.0:
            continue
        ce = cells[mask]
        ze = outcomes[mask]
        we_norm = we / float(np.sum(we))

        u_c, inv_c = np.unique(ce, return_inverse=True)
        u_z, inv_z = np.unique(ze, return_inverse=True)
        joint = np.zeros((len(u_c), len(u_z)), dtype=np.float64)
        np.add.at(joint, (inv_c, inv_z), we_norm)
        pc = joint.sum(axis=1, keepdims=True)
        pz = joint.sum(axis=0, keepdims=True)
        nz = joint > 0.0
        mi_e = float(np.sum(joint[nz] * np.log2(joint[nz] / (pc @ pz)[nz])))
        mi += pe * max(0.0, mi_e)
    return mi


def ecological_differentiation(
    cells: np.ndarray,
    outcomes: np.ndarray,
    envs: np.ndarray,
    n_perm: int = 100,
    seed: int = 0,
    weights: Optional[np.ndarray] = None,
) -> Dict[str, float]:
    """Coordinate 1: D_t = I(C; Z | E) with within-environment permutation null correction."""
    cells = np.asarray(cells)
    outcomes = np.asarray(outcomes)
    envs = np.asarray(envs)
    raw_mi = conditional_mutual_information(cells, outcomes, envs, weights)
    rng = np.random.default_rng(seed)
    nulls = np.empty(n_perm, dtype=np.float64)
    for k in range(n_perm):
        perm_z = outcomes.copy()
        for e in np.unique(envs):
            idx = np.flatnonzero(envs == e)
            perm_z[idx] = perm_z[rng.permutation(idx)]
        nulls[k] = conditional_mutual_information(cells, perm_z, envs, weights)
    null_mean = float(np.mean(nulls))
    return {
        "raw_cmi_bits": raw_mi,
        "null_mean_bits": null_mean,
        "corrected_d_bits": max(0.0, raw_mi - null_mean),
        "p_value": float((np.sum(nulls >= raw_mi) + 1) / (n_perm + 1)),
    }


def convex_hull_linf_margin(v: np.ndarray, archive: np.ndarray) -> Tuple[float, np.ndarray]:
    """Exact LP for n_c = min_{q in Delta(A)} ||v - A^T q||_inf.
    archive shape: (K, D), v shape: (D,). Returns (margin, optimal_q).
    """
    v = np.asarray(v, dtype=np.float64)
    A = np.asarray(archive, dtype=np.float64)
    if A.ndim != 2 or A.shape[0] == 0:
        return float(np.max(np.abs(v))), np.array([], dtype=np.float64)
    K, D = A.shape
    # Variables x = [q_0 .. q_{K-1}, t]
    # Minimize t subject to:
    #   A^T q - t <= v   and   -A^T q - t <= -v,   sum(q) == 1,   q >= 0, t >= 0
    c = np.zeros(K + 1, dtype=np.float64)
    c[K] = 1.0
    A_ub = np.zeros((2 * D, K + 1), dtype=np.float64)
    b_ub = np.zeros(2 * D, dtype=np.float64)
    A_ub[:D, :K] = A.T
    A_ub[:D, K] = -1.0
    b_ub[:D] = v
    A_ub[D:, :K] = -A.T
    A_ub[D:, K] = -1.0
    b_ub[D:] = -v
    A_eq = np.zeros((1, K + 1), dtype=np.float64)
    A_eq[0, :K] = 1.0
    b_eq = np.array([1.0], dtype=np.float64)
    bounds = [(0.0, 1.0)] * K + [(0.0, None)]
    res = linprog(c, A_ub=A_ub, b_ub=b_ub, A_eq=A_eq, b_eq=b_eq, bounds=bounds, method="highs")
    if not res.success:
        raise RuntimeError(f"convex_hull_linf_margin LP failed: {res.message}")
    return float(max(0.0, res.x[K])), res.x[:K]


def archive_hull_expansion(
    cell_vectors: np.ndarray,
    cell_probs: np.ndarray,
    archive_vectors: np.ndarray,
    delta: float = 0.02,
) -> Dict[str, object]:
    """Coordinate 2: N_t = sum_c p_t(c) * max(0, n_c - delta)."""
    cell_vectors = np.asarray(cell_vectors, dtype=np.float64)
    cell_probs = np.asarray(cell_probs, dtype=np.float64)
    cell_probs = cell_probs / max(1e-12, float(np.sum(cell_probs)))
    margins = []
    nt = 0.0
    for i in range(cell_vectors.shape[0]):
        m, _ = convex_hull_linf_margin(cell_vectors[i], archive_vectors)
        margins.append(m)
        nt += float(cell_probs[i]) * max(0.0, m - delta)
    return {
        "expansion_nt": nt,
        "max_margin": float(max(margins)) if margins else 0.0,
        "cell_margins": margins,
    }


def hodge_cycling_decomposition(M: np.ndarray) -> Dict[str, float]:
    """Coordinate 3a: Antisymmetrized payoff matrix Hodge decomposition M_ij = u_i - u_j + R_ij.
    Exact closed form: u_i = (1/N) sum_j M_ij (since M is skew-symmetric, sum_i u_i = 0!).
    """
    M = np.asarray(M, dtype=np.float64)
    M_skew = 0.5 * (M - M.T)
    n = M_skew.shape[0]
    u = np.mean(M_skew, axis=1)
    T = u[:, None] - u[None, :]
    R = M_skew - T
    norm_m2 = float(np.sum(M_skew * M_skew))
    norm_r2 = float(np.sum(R * R))
    cyclic_frac = (norm_r2 / norm_m2) if norm_m2 > 1e-15 else 0.0
    return {
        "cyclic_residual_frac": cyclic_frac,
        "transitive_frac": max(0.0, 1.0 - cyclic_frac),
        "frobenius_norm": float(np.sqrt(norm_m2)),
    }


def security_value_lp(M_curr_arch: np.ndarray) -> Dict[str, float]:
    """Coordinate 3b: Exact finite zero-sum security value V_t = max_p min_q p^T M q via LP."""
    M = np.asarray(M_curr_arch, dtype=np.float64)
    m, n = M.shape
    # Shift matrix so value is strictly positive (keeps LP clean with unbounded v)
    # Maximize v  <=>  minimize -v  subject to  -M^T p + v <= 0, sum(p) == 1, p >= 0
    c = np.zeros(m + 1, dtype=np.float64)
    c[m] = -1.0
    A_ub = np.zeros((n, m + 1), dtype=np.float64)
    A_ub[:, :m] = -M.T
    A_ub[:, m] = 1.0
    b_ub = np.zeros(n, dtype=np.float64)
    A_eq = np.zeros((1, m + 1), dtype=np.float64)
    A_eq[0, :m] = 1.0
    b_eq = np.array([1.0], dtype=np.float64)
    bounds = [(0.0, 1.0)] * m + [(None, None)]
    res_p = linprog(c, A_ub=A_ub, b_ub=b_ub, A_eq=A_eq, b_eq=b_eq, bounds=bounds, method="highs")
    if not res_p.success:
        raise RuntimeError(f"security_value_lp primal failed: {res_p.message}")
    v_primal = float(res_p.x[m])

    # Dual check: minimize w subject to M q - w <= 0, sum(q) == 1, q >= 0
    c_d = np.zeros(n + 1, dtype=np.float64)
    c_d[n] = 1.0
    A_ub_d = np.zeros((m, n + 1), dtype=np.float64)
    A_ub_d[:, :n] = M
    A_ub_d[:, n] = -1.0
    b_ub_d = np.zeros(m, dtype=np.float64)
    A_eq_d = np.zeros((1, n + 1), dtype=np.float64)
    A_eq_d[0, :n] = 1.0
    b_eq_d = np.array([1.0], dtype=np.float64)
    bounds_d = [(0.0, 1.0)] * n + [(None, None)]
    res_d = linprog(c_d, A_ub=A_ub_d, b_ub=b_ub_d, A_eq=A_eq_d, b_eq=b_eq_d, bounds=bounds_d, method="highs")
    v_dual = float(res_d.x[n]) if res_d.success else float("nan")
    return {
        "security_value": v_primal,
        "primal_dual_gap": abs(v_primal - v_dual),
    }


def run_known_answer_fixtures() -> None:
    """Astra's exact 60-second known-answer verification fixtures."""
    print("=== Astra 3-Coordinate OEE Known-Answer Fixtures ===")

    # Fixture 1: Neutral duplication invariance + zero novelty for identical archive
    arch = np.array([[1.0, 0.0, 0.0], [0.0, 1.0, 0.0]])
    mix = np.array([[0.5, 0.5, 0.0], [1.0, 0.0, 0.0]])
    ex_id = archive_hull_expansion(mix, np.array([0.5, 0.5]), arch, delta=0.0)
    print(f"  Fixture 1 (mixture of archive)   : N_t={ex_id['expansion_nt']:.6f} (expected 0.0)")
    assert ex_id["expansion_nt"] < 1e-9

    # Neutral duplication of genomes (weighted to preserve population frequencies)
    cells_base = np.array([0, 0, 1, 1, 2, 2])
    outs_base = np.array([0, 0, 1, 1, 2, 2])
    envs_base = np.array([0, 1, 0, 1, 0, 1])
    cmi_base = conditional_mutual_information(cells_base, outs_base, envs_base)
    cmi_dup = conditional_mutual_information(
        np.repeat(cells_base, 3), np.repeat(outs_base, 3), np.repeat(envs_base, 3)
    )
    print(f"  Fixture 1b (neutral duplication) : CMI base={cmi_base:.6f} vs dup={cmi_dup:.6f}")
    assert abs(cmi_base - cmi_dup) < 1e-12

    # Fixture 2: Exact balanced Rock-Paper-Scissors (after all 3 enter archive)
    M_rps = np.array([[0.0, 1.0, -1.0], [-1.0, 0.0, 1.0], [1.0, -1.0, 0.0]])
    rps_arch = np.eye(3)
    rps_exp = archive_hull_expansion(rps_arch, np.array([1 / 3, 1 / 3, 1 / 3]), rps_arch, delta=0.0)
    rps_hodge = hodge_cycling_decomposition(M_rps)
    rps_sec = security_value_lp(M_rps)
    print(
        f"  Fixture 2 (balanced RPS)         : N_t={rps_exp['expansion_nt']:.4f} "
        f"cyclic_res={rps_hodge['cyclic_residual_frac']:.4f} "
        f"V_t={rps_sec['security_value']:+.4f} gap={rps_sec['primal_dual_gap']:.1e}"
    )
    assert rps_exp["expansion_nt"] < 1e-9
    assert abs(rps_hodge["cyclic_residual_frac"] - 1.0) < 1e-9
    assert abs(rps_sec["security_value"]) < 1e-9 and rps_sec["primal_dual_gap"] < 1e-9

    # Fixture 3: Novel orthogonal specialist (0, 0, 1) outside {(1,0,0), (0,1,0)}
    v_new = np.array([[0.0, 0.0, 1.0]])
    ex_new = archive_hull_expansion(v_new, np.array([1.0]), arch, delta=0.0)
    print(f"  Fixture 3 (novel orthogonal)     : margin={ex_new['max_margin']:.6f} N_t={ex_new['expansion_nt']:.6f} (expected 1.0)")
    assert abs(ex_new["max_margin"] - 1.0) < 1e-9 and abs(ex_new["expansion_nt"] - 1.0) < 1e-9

    # Fixture 4: Pure transitive dominance ladder (cyclic_residual = 0.0, V_t > 0 for new top)
    M_trans = np.array([[0.0, -1.0, -2.0], [1.0, 0.0, -1.0], [2.0, 1.0, 0.0]])
    tr_hodge = hodge_cycling_decomposition(M_trans)
    tr_sec = security_value_lp(M_trans[2:3, :2])  # new top vs archive {0, 1}
    print(
        f"  Fixture 4 (transitive advance)   : cyclic_res={tr_hodge['cyclic_residual_frac']:.4f} "
        f"V_t={tr_sec['security_value']:+.4f} (expected 0.0, +1.0)"
    )
    assert tr_hodge["cyclic_residual_frac"] < 1e-9 and abs(tr_sec["security_value"] - 1.0) < 1e-9

    print("ALL ASTRA 3-COORDINATE OEE KNOWN-ANSWER FIXTURES PASSED!")


if __name__ == "__main__":
    run_known_answer_fixtures()
