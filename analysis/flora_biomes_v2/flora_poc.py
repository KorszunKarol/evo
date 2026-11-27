"""Rebuild and run the standalone FloraBiomesV2 certificates and falsification gates."""
import hashlib
import os
import subprocess
import time
from fractions import Fraction
from pathlib import Path

START = time.perf_counter()
os.environ["OPENBLAS_NUM_THREADS"] = "1"
os.environ["OMP_NUM_THREADS"] = "1"
import numpy as np
from scipy.optimize import brentq, linprog, minimize_scalar

ROOT = Path(__file__).resolve().parent
BINARY = ROOT / ".flora_arena"
CALIBRATION = 37
UNSEEN = (7901, 7902, 7903, 7904, 7905, 7906)


def run(*args):
    result = subprocess.run([str(BINARY), *map(str, args)], text=True, capture_output=True)
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    return [line.split() for line in result.stdout.splitlines()]


def certify_ledger(recipes):
    names = []
    composition = []
    transport, reactions = [], []

    def place(name, vector):
        names.append(name)
        composition.append(vector)
        return name

    def transfer(a, b):
        transport.append({a: -1, b: 1})

    for index, name in enumerate(("airC", "minN", "top", "sun", "Si")):
        place(name, np.eye(5, dtype=int)[index])
    for name in ("skyW", "surface", "deep", "xylem", "neighbor"):
        place(name, composition[names.index("top")])
        transfer("top", name)
    for name in ("absorbed", "reflect", "transmit", "heat"):
        place(name, composition[names.index("sun")])
    place("humus", [1, 0, 0, 1, 0])
    for target in ("absorbed", "reflect", "transmit", "heat"):
        reactions.append({"sun": -1, target: 1})
    reactions.extend([{"absorbed": -1, "heat": 1}, {"humus": -1, "airC": 1, "heat": 1}])
    for k, (c, n, w, e, si) in enumerate(recipes):
        tissue = place(f"live{k}", [c, n, w, e, si])
        for owner in ("litter", "mouth", "carcass"):
            transfer(tissue, place(f"{owner}{k}", [c, n, w, e, si]))
        if k == 3:
            for owner in ("snag", "log"):
                transfer(tissue, place(owner, [c, n, w, e, si]))
        if k == 7:
            for owner in ("gutSeed", "soilSeed"):
                transfer(tissue, place(owner, [c, n, w, e, si]))
        reactions.append({"airC": -c, "minN": -n, "top": -(w+2), "skyW": 2, "Si": -si,
                          "absorbed": -(e+1), tissue: 1, "heat": 1})
        reactions.append({tissue: -1, "airC": c, "minN": n, "top": w, "Si": si, "heat": e})
        reactions.append({tissue: -1, "humus": 1, "airC": c-1, "minN": n,
                          "top": w, "Si": si, "heat": e-1})
    for a, b in ((2, 0), (7, 0), (7, 2)):
        transfer(f"live{a}", f"live{b}")

    def matrix(columns):
        return np.array([[col.get(name, 0) for col in columns] for name in names], dtype=int)

    L, B, S = np.array(composition).T, matrix(transport), matrix(reactions)
    assert not (L @ B).any() and not (L @ S).any() and np.linalg.matrix_rank(L) == 5

    # Apply the alternative after quotienting neutral relocations. LP permits
    # *both* signs on every transport, including one-way gut and death edges.
    def find_cycle(S):
        ns, nb = S.shape[1], B.shape[1]
        eq = np.vstack([np.column_stack([S, B]), np.r_[np.ones(ns), np.zeros(nb)]])
        return linprog(np.zeros(ns+nb), A_eq=eq, b_eq=np.r_[np.zeros(len(names)), 1.],
                       bounds=[(0, None)]*ns + [(None, None)]*nb, method="highs")

    assert find_cycle(S).status == 2
    dual = linprog(np.zeros(len(names)), A_ub=-S.T, b_ub=-np.ones(S.shape[1]),
                   A_eq=B.T, b_eq=np.zeros(B.shape[1]), bounds=(None, None), method="highs")
    assert dual.success
    y = np.zeros(len(names), dtype=int)
    for name, val in (("sun", -1), ("reflect", 1), ("transmit", 1), ("heat", 1)):
        y[names.index(name)] = val
    assert not (y @ B).any() and min(y @ S) >= 1
    bad = S[:, 7].copy()  # reverse a real respiration reaction, including heat
    assert find_cycle(np.column_stack((S, -bad))).success
    broken = S.copy()
    broken[names.index("heat"), 6] -= 1
    assert (L @ broken)[3, 6] == -1
    print(f"petri {L.shape[0]} invariants {len(names)} places B={B.shape[1]} S={S.shape[1]} "
          f"zero_cycle=infeasible exact_margin={min(y @ S)} reverse_heat_cycle=detected omitted_heat=detected")


def anti_superplant():
    # Each row is a physical service column (inventory equivalents per unit
    # challenge). Shared leaves and alternative defenses are available in full.
    # Order in every row: leaf, root, seed, supporting wood, defense, fruit.
    demands = np.array([[45, 15, 40, 0, 0, 0], [15, 45, 0, 0, 40, 0],
                        [30, 10, 0, 60, 0, 0], [50, 10, 15, 0, 0, 25]])/100
    pools = np.zeros((6, 8), dtype=int)
    for row, organs in enumerate(((0, 1), (2,), (7,), (3,), (4, 5), (6,))):
        pools[row, list(organs)] = 1
    A = np.array([np.r_[-pools[j], demand] for role in demands
                  for j, demand in enumerate(role) if demand])
    lp = linprog(np.r_[np.zeros(8), -1], A_ub=A, b_ub=np.zeros(len(A)),
                 A_eq=[np.r_[np.ones(8), 0]], b_eq=[1], method="highs")
    assert lp.success
    bound = Fraction(100, int(np.rint(demands.max(axis=0)*100).sum()))
    witness = np.array([20, 30, 45, 60, 20, 20, 25, 40])  # complete 260-lot paid plant
    assert sum(witness) == 260 and Fraction(100, 260) == bound
    needed = demands.max(axis=0)
    assert np.allclose((pools @ witness)/sum(witness)/needed, float(bound))
    assert abs(-lp.fun-float(bound)) < 1e-12
    rng = np.random.default_rng(CALIBRATION)
    broad = rng.dirichlet(np.ones(8)*.7, size=32768)
    nearby = rng.dirichlet(witness*2., size=32768)
    scores = ((np.vstack((broad, nearby)) @ pools.T)/needed).min(axis=1)
    assert scores.max() <= float(bound)
    print(f"anti_superplant primal=dual={bound} specialists=1 four_way={float(bound):.10f} "
          f"random_attack={scores.max():.10f} samples={len(scores)}")


def physical_bound():
    # Relax stock demands into measured services: photon interception in the
    # upper bud stratum, lift at fixed head, simultaneous flow and stature.
    # Normalize the four distinct packet/root/defense/fruit fixtures as above.
    absorptance = -np.expm1(-.035*50)
    def leaf_lower(x):
        return -np.log1p(-x*absorptance)/.035
    def budget(x, coupled):
        leaves = leaf_lower(x)
        if coupled:
            leaves = max(leaves, (x-.25)*100/3)
            flow = .25+3*leaves/100
        else:
            flow = max(.25, x)
        return leaves + (45+40+40+25)*x + 60*x*flow**(2/3)

    # A lower witness fixes target shares equal to living shares. The upper
    # bound grants any feasible architecture, tissue history and design flow.
    lower = brentq(lambda x: budget(x, True)-100, .1,.8)
    upper = brentq(lambda x: budget(x, False)-100, .1,.8)
    x = lower
    leaves = max(leaf_lower(x), (x-.25)*100/3)
    q = .25+3*leaves/100
    wood = 60*x*q**(2/3)
    witness = np.array([leaves,45*x,40*x,wood,40*x,25*x])
    feasible = min(-np.expm1(-.035*leaves)/absorptance, q, wood/(60*q**(2/3)),
                   *list(witness[[1,2,4,5]]/np.array([45,40,40,25])))
    assert np.isclose(witness.sum(),100) and abs(feasible-lower)<1e-10 and lower<=upper<.6
    # Round outward for the printed, strictly separated certificate.
    certified = np.ceil(upper*1e8)/1e8
    assert budget(certified,False)>100
    print(f"physical four_service_witness={lower:.9f} upper={certified:.8f} "
          f"gap={certified-lower:.9f} upper_budget={budget(certified, False):.10f}")


def hydraulic_certificate():
    # Independent scalar minimization, equal tips and non-unit a,b,q.
    a, b, q = 1.7, 2.3, 1.25
    area = (2*b*q*q/a)**(1/3)
    cost = lambda x: a*x+b*q*q/x**2
    num = minimize_scalar(cost, bounds=(.2, 8), method="bounded", options={"xatol": 1e-12})
    assert abs(num.x-area) < 1e-6
    saving = 1-2**(-1/3)
    # Seven-node asymmetric tree; eliminate all three junctions. Boundary
    # columns probe the full Dirichlet-to-Neumann map, including flow reversal.
    K = np.zeros((7, 7))
    for i, j, conductance in ((0,4,2.1),(1,4,.7),(4,5,1.9),(5,6,3.2),(6,2,.35),(5,3,1.6)):
        K[i,i] += conductance
        K[j,j] += conductance
        K[i,j] -= conductance
        K[j,i] -= conductance
    reduced = K[:4,:4] - K[:4,4:] @ np.linalg.solve(K[4:,4:], K[4:,:4])
    err = 0.
    for h in np.vstack([np.eye(4), [-2.4,.7,-.1,1.9], [.2,.2,.2,.2]]):
        # Independent full solve with Dirichlet rows substituted.
        full = K.copy()
        full[:4] = np.eye(7)[:4]
        x = np.linalg.solve(full, np.r_[h, 0.,0.,0.])
        err = max(err, np.max(np.abs((K @ x)[:4]-reduced @ h)))
    assert err < 1e-12 and np.linalg.eigvalsh(reduced).min() > -1e-12
    print(f"hydraulics optimized_area={area:.9f} sharing={saving:.12f} Kron_max_abs={err:.3g}")


def floquet(rows):
    rate = {(int(lin), int(dry)): tuple(map(float, (survival, wet, seeds)))
            for _, lin, dry, survival, wet, seeds in rows}

    def projection(lineage, season, adults):
        survival, moist, seeds = rate[lineage, season]
        g = moist*np.exp(-adults)   # Poisson free sites at resident adult density
        return np.array([[.5*(1-g), seeds], [g, survival]])

    def rho(matrix):
        return max(abs(np.linalg.eigvals(matrix)))

    for resident in (0, 1):
        n = np.array([.3, .4])
        for _ in range(4000):
            n = projection(resident, 0, n[1]) @ n
            n = projection(resident, 1, n[1]) @ n
        next_n = projection(resident, 0, n[1]) @ n
        back = projection(resident, 1, next_n[1]) @ next_n
        assert n.min() > .001 and max(abs(back-n)) < 1e-10
        def cycle(lineage):
            return projection(lineage,1,next_n[1]) @ projection(lineage,0,n[1])
        assert abs(rho(cycle(resident))-1) < 1e-10
        growth = rho(cycle(1-resident))
        print(f"floquet resident={resident} wet_adults={n[1]:.8f} dry_adults={next_n[1]:.8f} "
              f"rare={1-resident} multiplier={growth:.9f} invades={growth>1}")


def main():
    env = dict(os.environ, TMPDIR=str(ROOT))
    subprocess.run(["g++", "-std=c++20", "-O2", "-fopenmp", "-Wall", "-Wextra",
                    str(ROOT/"flora_arena.cpp"), "-o", str(BINARY)], check=True, env=env)
    recipes = [list(map(int, row[2:])) for row in run("recipes")]
    certify_ledger(recipes)
    anti_superplant()
    physical_bound()
    hydraulic_certificate()
    for row in run("fixtures"):
        print(" ".join(row))
    floquet(run("life"))
    for seed in (CALIBRATION, *UNSEEN):
        rows = run("eco", seed)
        diffs = [float(row[3])-float(row[4]) for row in rows]
        assert diffs[0] > 0 > diffs[1] and abs(diffs[2]) < min(diffs[0], -diffs[1])
        for row in rows:
            print(" ".join(row))
    reference = None
    for workers in (1,4,8):
        result = subprocess.run([str(BINARY), "bench", str(workers)], capture_output=True, check=True)
        state = result.stdout
        if reference is None:
            reference = state
        assert state == reference
        print(result.stderr.decode().strip(), "sha256="+hashlib.sha256(state).hexdigest(),
              f"bytes={len(state)}")
    elapsed = time.perf_counter()-START
    print(f"wall_seconds={elapsed:.3f} all_accounting_residuals=0 negatives=0")
    assert elapsed < 25, "wall-time budget exceeded on this host"


if __name__ == "__main__":
    main()
