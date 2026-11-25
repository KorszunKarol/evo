"""Mean corrected brain metrics over every alive genome in OEE cohort files: python3 cohort_brains.py RUN_DIR..."""
import struct, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from score import _FlatTable, _brain_counts

for run in sys.argv[1:]:
    for cohort in sorted(Path(run).glob('*/alive_genomes.cohort')):
        data = cohort.read_bytes(); count = struct.unpack_from('<Q', data, 12)[0]; off = 20
        rows = []
        for _ in range(count):
            gid, size = struct.unpack_from('<QQ', data, off); off += 16
            g = _FlatTable(data[off:off + size], struct.unpack_from('<I', data, off)[0]); off += size
            mods = g.vector(11, True)
            b = [_brain_counts(m.scalar(0, 'B'), m.table(1), m.table(2), m.table(3)) for m in mods]
            kinds = [m.scalar(0, 'B') for m in mods]
            if not mods:
                b = [_brain_counts(g.scalar(7, 'B'), g.table(8), g.table(9), g.table(10), g.table(20))]
            rows.append((sum(x[0] for x in b), sum(x[1] for x in b), sum(x[2] for x in b), sum(x[3] for x in b), len(mods), kinds.count(1)))
        n = len(rows) or 1
        mean = [sum(r[i] for r in rows) / n for i in range(6)]
        grown = sum(1 for r in rows if r[2] or r[3])
        print(f"{cohort.parent}: genomes={len(rows)} hidden={mean[0]:.1f} links={mean[1]:.0f} neat_hidden={mean[2]:.2f} "
              f"neat_grown_links={mean[3]:.2f} modules={mean[4]:.2f} neat_modules={mean[5]:.2f} genomes_with_growth={grown}")
