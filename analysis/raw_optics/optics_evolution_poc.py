"""Run the standalone raw-optics arena and its matched experiments. Python 3 / Linux, C++20."""
import argparse
import csv
import io
import os
from pathlib import Path
import subprocess
import time
from contextlib import contextmanager

import numpy as np

ROOT = Path(__file__).resolve().parent
SEEDS = (149, 283, 419, 557, 683, 821)
LONG = ("coupled", "drift", "free_eye")
CLAMPS = ("red_eye", "blue_eye", "red_back", "blue_back")
COLD = ("blind", "blind_open", "random_affinity")


@contextmanager
def native_arena():
    """Keep compiler intermediates in the experiment directory and the executable in memory."""
    fd = os.memfd_create("optics-arena")
    binary = f"/proc/self/fd/{fd}"
    try:
        subprocess.run(
            ["c++", "-std=c++20", "-O2", "-ffp-contract=off", "-pipe", "-pthread", "-Wall", "-Wextra",
             str(ROOT / "optics_arena.cpp"), "-o", binary],
            pass_fds=(fd,), env={**os.environ, "TMPDIR": str(ROOT)}, check=True,
        )

        def run(*args):
            return subprocess.check_output([binary, *map(str, args)], pass_fds=(fd,), text=True)
        yield run
    finally:
        os.close(fd)


def trace(run, mode, seed, rounds):
    rows = list(csv.DictReader(io.StringIO(run(mode, seed, rounds))))
    return {
        k: np.array([int(r[k]) for r in rows], dtype=np.uint64) if k == "digest"
        else np.array([float(r[k]) for r in rows])
        for k in rows[0] if k != "mode"
    }


def late_metric(d, key, start=450):
    return np.mean(d[key][d["tick"] >= start])


def dynamics(d, free_bands):
    # Compare the same historical eye against spectral records of past and future prey.
    # At lag zero both terms refer to the identical distribution. Green is standardized to match.
    indices = np.flatnonzero((d["tick"] >= 180) & (d["tick"] <= 870))
    indices = indices[(d["nh"][indices] > 0) & (d["ng"][indices-3] > 0) & (d["ng"][indices+3] > 0)]
    change = d["qr"][indices]*(d["pr"][indices-3]-d["pr"][indices+3])
    change += d["qb"][indices]*(d["pb"][indices-3]-d["pb"][indices+3])
    if free_bands:
        change -= d["prb"][indices-3]-d["prb"][indices+3]
    time_shift = np.mean(change)
    # Bin means smooth census noise. Units are total trait change per ten *lineage* generations.
    turnovers = []
    for trait, gen in (("p", "gg"), ("q", "hg")):
        windows = [np.flatnonzero((d["tick"] >= a) & (d["tick"] < a+60)) for a in range(180, 900, 60)]
        bins = [d[trait][w].mean() for w in windows]
        elapsed = d[gen][windows[-1]].mean() - d[gen][windows[0]].mean()
        turnovers.append(10*np.abs(np.diff(bins)).sum()/elapsed if elapsed > 0 else np.nan)
    return (time_shift, *turnovers)


def suite(run, figure=False):
    import optics_theory
    optics_theory.check()
    print(run("selftest"), end="")
    results = {mode: [trace(run, mode, s, 900 if mode in LONG else 180) for s in SEEDS]
               for mode in LONG + CLAMPS + COLD}
    original = results["coupled"][0]
    replay = trace(run, "coupled", SEEDS[0], 900)
    assert all(np.array_equal(replay[k], original[k]) for k in original)
    assert all(np.all(d["residual"] == 0) for ds in results.values() for d in ds)
    print("seeds", *SEEDS)
    print("identical replay, final full-state digest", int(original["digest"][-1]))
    print("mode          N    grazers hunters  live  g_error g_split silent gap    transplant   shift    p/10g q/10g")
    for mode in LONG:
        ds = results[mode]
        numbers = [[late_metric(d, k) for k in ("ng","nh","mismatch","separation","silent","gap","transplant")]
                   for d in ds]
        ng,nh,err,sep,silent,gap,swap = np.mean(numbers, axis=0)
        shifts = np.array([dynamics(d, mode == "free_eye") for d in ds])
        shift, pt, qt = np.mean(shifts, axis=0)
        live = sum(d["ng"][-1] > 0 and d["nh"][-1] > 0 for d in ds)
        print(f"{mode:11} {ng+nh:5.1f} {ng:7.1f} {nh:6.1f} {live:4}  {err:.4f}  {sep:.4f} "
              f"{silent:.4f} {gap:.4f} {swap:9.4f}  {shift:8.5f} {pt:.3f} {qt:.3f}")
        print("  seed-wise time shift", *[round(x,5) for x in shifts[:,0]])
        print("  inherited G error and patch split", *[round(np.mean([late_metric(d,k) for d in ds]),5)
                                                       for k in ("gene_error","gene_split")])
    for control in ("drift","free_eye"):
        for k in ("mismatch","separation","silent","gap","transplant"):
            delta = np.array([late_metric(a,k)-late_metric(b,k)
                              for a,b in zip(results["coupled"],results[control])])
            print(f"coupled minus {control:8} {k:10} mean {delta.mean():+.5f} "
                  f"paired seed range [{delta.min():+.5f}, {delta.max():+.5f}]")
    for m1,m2,k in (("blue_eye","red_eye","p"), ("red_back","blue_back","q")):
        a = np.array([late_metric(d,k,140) for d in results[m1]])
        b = np.array([late_metric(d,k,140) for d in results[m2]])
        print(f"{k} with {m1}/{m2} {a.mean():.4f}/{b.mean():.4f}, "
              f"paired responses {np.round(a-b,4).tolist()}")
    for mode in ("coupled", *COLD):
        ds = results[mode]
        for t in (60,180):
            i=t//10
            summary = np.mean([[d[k][i] for k in ("ng","nh","gb","hb","bites","kills")] for d in ds],axis=0)
            live = sum(d["ng"][i]>0 and d["nh"][i]>0 for d in ds)
            print(f"{mode:15} t={t:3} ng nh births_g births_h bites kills", *np.round(summary,1),
                  f"  both extant {live}/6")
    ds = results["coupled"]
    populations = np.concatenate([d["ng"]+d["nh"] for d in ds])
    print("all coupled ten-round censuses, N range", int(populations.min()), int(populations.max()),
          "share in [300,500]", round(np.mean((populations>=300)&(populations<=500)),4))
    print("founder error, split", *[round(np.mean([d[k][0] for d in ds]),5)
                                   for k in ("mismatch","separation")])
    for k in ("ng","nh","gg","hg","gb","hb","bites","kills"):
        end = [d[k][-1] for d in ds]
        print(f"coupled final {k:5} mean {np.mean(end):.3f}  range {min(end):.3f}..{max(end):.3f}")
    print("seed coupled samples t, p, q, mismatch, N")
    for t in range(0,901,60):
        i=t//10
        print(t,*(round(original[k][i],5) for k in ("p","q","mismatch")),
              int(original["ng"][i]+original["nh"][i]))
    for mode in ("random_affinity","blind_open"):
        print(mode, "grazer persistence", sum(d["ng"][-1]>0 for d in results[mode]),
              "hunter persistence", sum(d["nh"][-1]>0 for d in results[mode]))
    if figure:
        draw_figure(results)
    baseline = None
    for workers in (1,4):
        timing = run("benchmark",3600,workers).strip().split(",")
        print("C++ benchmark ticks, workers, ms/tick, digest", *timing)
        if baseline is None:
            baseline = timing[-1]
        else:
            assert timing[-1] == baseline


def draw_figure(results):
    from matplotlib.figure import Figure

    fig = Figure(figsize=(8.0, 5.8), constrained_layout=True)
    axes = fig.subplots(2, 1, gridspec_kw={"height_ratios": [1, 1.25]})
    colors = ("#17685e", "#9b6635", "#536883")
    labels = ("Inheritable color", "Color drift", "Free two-band eye")
    metrics = ("mismatch", "silent", "gap")
    ax = axes[0]
    for j, (mode, color) in enumerate(zip(LONG, colors)):
        ds = results[mode]
        x = np.arange(3)+(j-1)*.22
        values = np.array([[late_metric(d, key) for d in ds] for key in metrics])
        ax.bar(x, values.mean(axis=1), width=.18, color=color, alpha=.83, label=labels[j])
        for point, v in zip(x, values):
            ax.scatter(point+np.linspace(-.042,.042,len(v)),v,s=9,facecolor="white",
                       edgecolor=color, linewidth=.8, zorder=3)
    ax.set(xticks=range(3), xticklabels=("Habitat color error", "Silent exposure", "Observer gap"),
           ylim=(0,.52), ylabel="Fraction or linear albedo")
    ax.set_title("Habitat matching and perceptual confusion", loc="left", fontweight="bold")
    ax.legend(frameon=False, loc="upper center", ncol=3, fontsize=8)
    ax = axes[1]
    d = results["coupled"][0]
    ax.plot(d["tick"],d["p"],c=colors[0],lw=2,label="Prey red pigment fraction")
    ax.plot(d["tick"],d["q"],c="#a84932",lw=2,label="Predator red receptor fraction")
    ax.set(xlim=(0,900),ylim=(0,1),xlabel="Ecological round",ylabel="Population mean")
    ax.set_title(f"Appearance and receptor evolution in seed {SEEDS[0]}", loc="left", fontweight="bold")
    ax.legend(frameon=False, loc="upper left", ncol=2, fontsize=8)
    for ax in axes:
        ax.spines["right"].set_visible(False)
        ax.spines["top"].set_visible(False)
        ax.grid(axis="y",color="#e2e4e1",lw=.6)
        ax.set_axisbelow(True)
    fig.savefig(ROOT / "optics_results.png", dpi=160)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--trace", choices=LONG+CLAMPS+COLD, help="emit every tenth census as CSV")
    parser.add_argument("--figure", action="store_true", help="also write optics_results.png (Matplotlib)")
    parser.add_argument("--seed", type=int, default=SEEDS[0])
    parser.add_argument("--rounds", type=int, default=900)
    args=parser.parse_args()
    if args.rounds < 0:
        parser.error("rounds must be nonnegative")
    start=time.perf_counter()
    with native_arena() as run:
        if args.trace:
            print(run(args.trace,args.seed,args.rounds), end="")
        else:
            suite(run, args.figure)
            print(f"compile, ecology, theory, replay and benchmark {time.perf_counter()-start:.2f} s")


if __name__ == "__main__":
    main()
