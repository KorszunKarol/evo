"""Mean Affinity brain metrics over every alive genome in OEE cohort files.

Usage: python3 cohort_brains.py RUN_DIR...
"""

import sys
from pathlib import Path

from score import cohort_complexity

for run in sys.argv[1:]:
    for cohort in sorted(Path(run).glob('*/alive_genomes.cohort')):
        report = cohort_complexity(cohort)
        means = report['means']
        hidden = means['brain_nodes']
        connections = means['brain_connections']
        metrics = f'hidden={hidden:.1f} links={connections:.0f}' if hidden is not None else 'Affinity metrics unavailable'
        print(f"{cohort.parent}: genomes={report['cohort_genomes']} {metrics}")
