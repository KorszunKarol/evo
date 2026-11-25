"""Carrying-capacity model from plant_community_probe flows.

K_H = NPP_grazed(g) / c_H, where c_H is the plant energy one herbivore removes per second at
steady state (its burn divided by assimilation) and NPP_grazed is linear in plant_growth_scale g
(potential_npp = growth_rate * g * ...; it is only headroom-capped when plants are full).
"""
import json
import sys

KINDS = ["ExternalInput", "MetabolicDissipation", "LocomotionDissipation", "HydrationDissipation",
         "HerbivoryConversion", "DigestionDissipation", "PredationConversion", "ReproductionConversion",
         "LifecycleAdjustment", "PlantSeedingAdjustment", "DeathExport", "PlantCleanupExport",
         "PopulationControlAdjustment", "GodToolAdjustment", "DiseaseDissipation"]


def windows(path):
    s = json.load(open(path))["samples"]
    for a, b in zip(s, s[1:]):
        dt = b["sim_time"] - a["sim_time"]
        n = 0.5 * (a["creatures"] + b["creatures"])
        f = b["flows_window_eu"]
        yield dict(t_min=b["sim_time"] / 60, n=n, H=b["genetic_herbivores"], C=b["genetic_carnivores"],
                   npp=f["primary_production"] / dt, assim=f["assimilated"] / dt,
                   burn=f["metabolic_movement"] / dt, repro=f["reproductive_investment"] / dt,
                   death=-f["effect_10"] / dt, plant_E=b["plant_energy"],
                   creature_E=b.get("stocks_eu", {}).get("creature_metabolic", 0.0),
                   carcass_E=b.get("stocks_eu", {}).get("carcass", 0.0))


if __name__ == "__main__":
    for path in sys.argv[1:]:
        print(path)
        print(" t_min     n     H     C   NPP/s assim/s burn/s burn/cap assim/cap plantE  carcassE")
        for w in windows(path):
            n = max(w["n"], 1e-9)
            print(f"{w['t_min']:6.1f} {w['n']:6.0f} {w['H']:5d} {w['C']:5d} {w['npp']:7.1f} {w['assim']:7.1f} "
                  f"{w['burn']:6.1f} {w['burn']/n:8.3f} {w['assim']/n:9.3f} {w['plant_E']:7.0f} {w['carcass_E']:8.0f}")
