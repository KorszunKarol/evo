"""Rosenzweig-MacArthur predator-prey model for the arbiter's evidence-first ruling.

    python3 analysis/predprey_model/model.py analysis/predprey_model/params.json
    python3 analysis/predprey_model/model.py --fit observed.json params.json [a,h]

The fit mode (arbiter follow-up 1) fits a, h, e, m to an observed series in 30-second bins,
{"t_min": [...], "H": [...], "P": [...]} with r and K fixed from the no-predator run (M2),
then requires the fitted model to reproduce the observed run (carnivore peak, herbivore
extinction time) before any switch prediction is trusted.

Prey H (herbivores), predators P (carnivores), individuals; time in minutes.

    dH/dt = r H (1 - H/K) - f(H) P
    dP/dt = e f(H) P - m P
    f(H)  = a H / (1 + a h H)        (Holling type II; h = 0 gives type I)

a: kills per predator-minute per prey (attack rate), h: handling minutes per kill,
e: predator births per kill (conversion), m: predator death rate per minute when not
eating (starvation), r, K: prey growth rate and carrying capacity without predators.

Finite populations: a population at or below `extinct_below` individuals is extinct (the
deterministic model would otherwise recover from fractional animals). Integration: RK4 at
dt = 0.01 min (checked against dt/2 in self_check()).

Outputs: the trough (minimum prey after the first peak), extinction times, equilibrium and
its stability (Rosenzweig-MacArthur: the coexistence point is stable iff H* > (K - 1/(a h))/2),
sensitivity of the trough to each constant, and predictions for switch runs S1-S3.
"""
import json
import sys


def simulate(p, H0, P0, minutes=30.0, dt=0.01, every=1.0):
    a, h, e, m, r, K = (p[k] for k in ("a", "h", "e", "m", "r", "K"))
    floor = p.get("extinct_below", 1.0)

    def deriv(H, P):
        f = a * H / (1.0 + a * h * H)
        return r * H * (1.0 - H / K) - f * P, e * f * P - m * P

    H, P, t = float(H0), float(P0), 0.0
    out = {"H_min_after_peak": float("inf"), "H_extinct_min": None, "P_extinct_min": None,
           "P_peak": P, "H_peak": H, "series": []}
    peaked = False
    while t < minutes:
        k1 = deriv(H, P)
        k2 = deriv(H + dt / 2 * k1[0], P + dt / 2 * k1[1])
        k3 = deriv(H + dt / 2 * k2[0], P + dt / 2 * k2[1])
        k4 = deriv(H + dt * k3[0], P + dt * k3[1])
        H += dt / 6 * (k1[0] + 2 * k2[0] + 2 * k3[0] + k4[0])
        P += dt / 6 * (k1[1] + 2 * k2[1] + 2 * k3[1] + k4[1])
        t += dt
        if H <= floor and out["H_extinct_min"] is None:
            out["H_extinct_min"] = round(t, 2)
            H = 0.0
        if P <= floor and out["P_extinct_min"] is None:
            out["P_extinct_min"] = round(t, 2)
            P = 0.0
        if P > out["P_peak"]:
            out["P_peak"] = P
        if H > out["H_peak"]:
            out["H_peak"] = H
        elif H < out["H_peak"] * 0.95:
            peaked = True
        if peaked:
            out["H_min_after_peak"] = min(out["H_min_after_peak"], H)
        if abs(t / every - round(t / every)) < dt / (2 * every):
            out["series"].append((round(t, 3), H, P))
    return out


def equilibrium(p):
    a, h, e, m, K = (p[k] for k in ("a", "h", "e", "m", "K"))
    denom = a * (e - m * h)
    if denom <= 0:
        return None  # Predators cannot break even at any prey density.
    H_star = m / denom
    if H_star >= K:
        return {"H": H_star, "P": 0.0, "stable": True, "note": "predators cannot persist (H* >= K)"}
    P_star = p["r"] / (a / (1 + a * p["h"] * H_star)) * (1 - H_star / K)
    stable = H_star > (K - 1.0 / (a * h)) / 2 if h > 0 else True
    return {"H": H_star, "P": P_star, "stable": stable,
            "note": "Hopf: stable iff H* > (K - 1/(a h))/2" if h > 0 else "type I: neutral/stable"}


def sensitivity(p, H0, P0, minutes):
    base = simulate(p, H0, P0, minutes)["H_min_after_peak"]
    rows = []
    for key in ("a", "h", "e", "m", "r", "K"):
        for factor in (0.5, 2.0):
            q = dict(p, **{key: p[key] * factor})
            rows.append((key, factor, round(simulate(q, H0, P0, minutes)["H_min_after_peak"], 2)))
    return base, rows


def self_check(p, H0, P0):
    coarse = simulate(p, H0, P0, 10.0, dt=0.01)["H_min_after_peak"]
    fine = simulate(p, H0, P0, 10.0, dt=0.005)["H_min_after_peak"]
    # The trough is sampled per step, so allow 1% between step sizes.
    assert abs(coarse - fine) <= 1e-2 * max(1.0, abs(fine)), (coarse, fine)
    # Known answer: without predators prey approach K.
    q = dict(p)
    lone = simulate(q, H0, 0.0, 60.0)
    assert abs(lone["series"][-1][1] - p["K"]) / p["K"] < 0.02, lone["series"][-1]


def fit(observed_path, params_path, free=("a", "h")):
    """Least squares on log(1 + count) over the observed bins. a, e and m trade off against each
    other (a known-answer test recovers a only to ~15% with all four free), so e and m should
    come from direct measurement (energy per birth, survival after the trough) and only the
    functional response (a, h) is fitted by default."""
    import numpy as np
    from scipy.optimize import minimize

    obs = json.load(open(observed_path))
    cfg = json.load(open(params_path))
    base = cfg["params"]
    # The model starts at the first observed bin, whatever its time.
    t_obs = np.asarray(obs["t_min"], dtype=float) - float(obs["t_min"][0])
    H_obs = np.asarray(obs["H"], dtype=float)
    P_obs = np.asarray(obs["P"], dtype=float)
    horizon = float(t_obs[-1])
    names = tuple(free)

    def run(theta):
        q = dict(base, **{k: float(np.exp(v)) for k, v in zip(names, theta)})
        series = simulate(q, H_obs[0], P_obs[0], horizon, dt=0.01, every=0.5)["series"]
        times = np.array([row[0] for row in series])
        H = np.interp(t_obs, times, [row[1] for row in series])
        P = np.interp(t_obs, times, [row[2] for row in series])
        return q, H, P

    def loss(theta):
        _, H, P = run(theta)
        return float(np.sum((np.log1p(H) - np.log1p(H_obs)) ** 2 + (np.log1p(P) - np.log1p(P_obs)) ** 2))

    # The extinction cut-off makes the loss surface jagged, so start Nelder-Mead from the best
    # point of a coarse log grid (each free constant from /8 to x8 of its initial value).
    import itertools
    grid_axes = [np.log(base[k]) + np.log(2.0) * np.arange(-3, 4) for k in names]
    start = min(itertools.product(*grid_axes), key=lambda theta: loss(np.array(theta)))
    best = minimize(loss, np.array(start), method="Nelder-Mead",
                    options={"maxiter": 4000, "xatol": 1e-5, "fatol": 1e-8})
    q, H, P = run(best.x)
    observed_extinct = next((float(t) for t, h in zip(t_obs, H_obs) if h < 1.0), None)
    model_run = simulate(q, H_obs[0], P_obs[0], horizon)
    print(json.dumps({
        "fitted": {k: q[k] for k in names}, "fixed": {"r": q["r"], "K": q["K"]},
        "loss": best.fun, "converged": bool(best.success),
        "reproduces": {
            "observed_P_peak": float(P_obs.max()), "model_P_peak": model_run["P_peak"],
            "observed_H_extinct_min": observed_extinct, "model_H_extinct_min": model_run["H_extinct_min"],
        },
        "equilibrium": equilibrium(q),
    }, indent=1, default=str))


def main(path):
    cfg = json.load(open(path))
    p = cfg["params"]
    H0, P0, minutes = cfg["H0"], cfg["P0"], cfg.get("minutes", 30.0)
    self_check(p, H0, P0)
    report = {"inputs": cfg, "equilibrium": equilibrium(p), "baseline": simulate(p, H0, P0, minutes)}
    base, rows = sensitivity(p, H0, P0, minutes)
    report["trough_sensitivity"] = {"baseline_trough": round(base, 2), "x0.5/x2": rows}
    switches = {
        "S1_founder_carnivores_3": simulate(p, H0, 3, minutes),
        "S2_conversion_x0.5": simulate(dict(p, e=p["e"] * 0.5), H0, P0, minutes),
        "S2_conversion_x0.25": simulate(dict(p, e=p["e"] * 0.25), H0, P0, minutes),
        "S3_encounter_x0.5": simulate(dict(p, a=p["a"] * 0.5), H0, P0, minutes),
    }
    report["switch_predictions"] = {k: {key: v[key] for key in
                                        ("H_extinct_min", "P_extinct_min", "H_min_after_peak", "P_peak")}
                                    for k, v in switches.items()}
    for k, v in report["switch_predictions"].items():
        q = {"S1_founder_carnivores_3": p, "S2_conversion_x0.5": dict(p, e=p["e"] * 0.5),
             "S2_conversion_x0.25": dict(p, e=p["e"] * 0.25), "S3_encounter_x0.5": dict(p, a=p["a"] * 0.5)}[k]
        v["equilibrium"] = equilibrium(q)
    for run in [report["baseline"], *switches.values()]:
        if run["H_min_after_peak"] == float("inf"):
            run["H_min_after_peak"] = None  # Prey never peaked within the horizon.
    report["baseline"].pop("series")
    print(json.dumps(report, indent=1, default=str))


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--fit":
        fit(sys.argv[2], sys.argv[3], *( [sys.argv[4].split(",")] if len(sys.argv) > 4 else []))
    else:
        main(sys.argv[1] if len(sys.argv) > 1 else "analysis/predprey_model/params.json")
