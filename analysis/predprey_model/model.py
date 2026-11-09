"""Rosenzweig-MacArthur predator-prey model for the arbiter's evidence-first ruling.

    python3 analysis/predprey_model/model.py analysis/predprey_model/params.json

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


def simulate(p, H0, P0, minutes=30.0, dt=0.01):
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
        if abs(t - round(t)) < dt / 2:
            out["series"].append((round(t), round(H, 1), round(P, 1)))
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
    main(sys.argv[1] if len(sys.argv) > 1 else "analysis/predprey_model/params.json")
