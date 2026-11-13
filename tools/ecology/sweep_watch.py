#!/usr/bin/env python3
"""Mid-run view of microcosm_sweep runs: latest census and predation funnel per run, read from
<out>/live/*.log while the sweep is going.

usage: sweep_watch.py OUT_DIR [OUT_DIR ...]

Columns: sim minute, herbivores and predators now, their range so far, then from the living
carnivores' lifetime ledgers: kills per predator-minute, energy offered per kill, mean herbivore
stored energy (what a kill can pay), and mean predator stored energy.
"""
import re, sys
from pathlib import Path

STATS = re.compile(r'\[t=([\d.]+)s\] entities=\d+ metabolism=(\d+) .*? herbivores=(\d+) ')
HUNT = re.compile(r'\[hunt t=([\d.]+)s\] (.*)')


def summary(path):
    census, hunt = [], None
    for line in path.read_text().splitlines():
        if (m := STATS.search(line)):
            t, total, h = m.groups()
            census.append((float(t) / 60, int(h), int(total) - int(h)))
        elif (m := HUNT.search(line)):
            hunt = {k: float(v) for k, v in (kv.split('=') for kv in m.group(2).split())}
    if not census:
        return f'{path.stem:>14s}: no census yet'
    t, h, p = census[-1]
    hs, ps = [c[1] for c in census], [c[2] for c in census]
    row = f'{path.stem:>14s}: t {t:5.1f} min | H {h:5d} ({min(hs)}-{max(hs)}) | P {p:4d} ({min(ps)}-{max(ps)})'
    if hunt and hunt['carn'] > 0:
        kills = hunt['kills']
        row += (f" | kills/pred-min {60 * kills / max(1.0, hunt['age_s']):.2f}"
                f" EU/kill {hunt['offered'] / kills if kills else 0:.1f}"
                f" herb E {hunt['herb_energy'] / max(1.0, hunt['herb']):.1f}"
                f" pred E {hunt['carn_energy'] / hunt['carn']:.1f}")
    return row


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    for out in sys.argv[1:]:
        logs = sorted(Path(out, 'live').glob('*.log'), key=lambda p: (len(p.stem), p.stem))
        print(f'{out}: {len(logs)} runs')
        for log in logs:
            print(summary(log))


if __name__ == '__main__':
    main()
