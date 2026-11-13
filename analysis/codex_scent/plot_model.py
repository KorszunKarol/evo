#!/usr/bin/env python3
"""Plot offline predictions; these curves are not production microcosm results."""
import csv
import json
from pathlib import Path

import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
import numpy as np

ROOT = Path(__file__).parent
summary = json.loads((ROOT / 'model.json').read_text())
with (ROOT / 'search.csv').open() as stream:
    trials = list(csv.DictReader(stream))

fig, axes = plt.subplots(1, 3, figsize=(15, 4.6), layout='constrained')
choices = [('oracle', 20., .01, '64 m oracle'),
           ('vision', 20., .01, 'Vision only'),
           ('scent', 10., .001, 'Scent, 10 s'),
           ('scent', 20., .001, 'Scent, 20 s'),
           ('scent', 40., .001, 'Scent, 40 s')]
for mode, tau, threshold, label in choices:
    curve = next(c for c in summary['curves']
                 if (c['mode'], c['half_life_s'], c['threshold']) == (mode, tau, threshold))
    h = np.array([p['H'] for p in curve['points']])
    rate = np.array([p['rate'] for p in curve['points']])
    line, = axes[0].plot(h, rate, 'o-', label=label)
    limits = []
    for count in h:
        values = [float(t['ideal_kills_per_predator_minute']) for t in trials
                  if (t['mode'], float(t['half_life_s']), float(t['threshold']), int(t['H']))
                  == (mode, tau, threshold, count)]
        limits.append((min(values), max(values)))
    limits = np.array(limits)
    axes[0].fill_between(h, limits[:, 0], limits[:, 1], color=line.get_color(), alpha=.08)
    axes[1].plot(h, rate / h, 'o-', color=line.get_color(), label=label)
axes[0].axhline(.6445, color='black', lw=1, ls=':', label='Maintenance reference')
axes[0].set_ylabel('Ideal kill proxy / predator-minute')
axes[0].set_title('Ideal controller, fixed prey count')
axes[0].legend(fontsize=8, loc='upper left')
axes[1].set_ylabel('Hazard per prey-minute for one predator')
axes[1].set_title('No demonstrated rare-prey refuge')
for axis in axes[:2]:
    axis.set_xscale('log', base=2)
    axis.set_xticks([5, 10, 20, 40, 80, 160, 320], labels=['5', '10', '20', '40', '80', '160', '320'])
    axis.set_xlabel('Prey count in 160 × 160 m world')
    axis.grid(alpha=.2)
for tau in (10., 20., 40.):
    points = [p for p in summary['point_source_profile'] if p['half_life_s'] == tau]
    radii = [p['radius_m'] for p in points]
    line, = axes[2].semilogy(radii, [p['grid_concentration'] for p in points], 'o-', label=f'{tau:g} s grid')
    axes[2].semilogy(radii, [p['point_source_continuum'] for p in points], '--', color=line.get_color(), alpha=.7)
axes[2].axhline(.001, color='black', lw=1, ls=':', label='Threshold 0.001')
axes[2].set_xlabel('Distance from stationary source, m')
axes[2].set_ylabel('Concentration, scent units/m²')
axes[2].set_title('Solid: 4 m cells; dashed: continuum')
axes[2].legend(fontsize=8)
axes[2].grid(alpha=.2)
fig.suptitle('Pre-implementation model — no production brains, cover, starvation or attack mechanics', fontsize=12)
fig.savefig(ROOT / 'model_prediction.png', dpi=170)
fig.savefig(ROOT / 'model_prediction.svg')
svg = ROOT / 'model_prediction.svg'
svg.write_text('\n'.join(line.rstrip() for line in svg.read_text().splitlines()) + '\n')
