#!/usr/bin/env python3
"""Job queue for microcosm runs: one server keeps every slot busy, jobs are added at any time, and
each result lands in its sweep's <out>/runs.jsonl the moment the run ends.

usage:
  run_queue.py serve [--slots 14] [--exit-when-empty]
  run_queue.py add --configs configs.json --seeds 1-7 [--minutes 20] --out DIR [--size 160]
                   [--binary build/linux-dev-fast/bin/sim_app] [--max-herbivores 2500] [--front]
  run_queue.py status            pending/running counts, and the live view of running sweeps
  run_queue.py report DIR        microcosm_sweep's summary over DIR/runs.jsonl so far

A job is one (config, seed). `add` snapshots the binary by content hash under .local/queue/bin, so a
rebuild never changes a queued job. Jobs run oldest first; --front puts a batch ahead of the rest.
A restarted server requeues the jobs that were running when it stopped.
"""
import argparse, hashlib, json, os, shutil, subprocess, sys, threading, time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import microcosm_sweep as sweep  # noqa: E402
import sweep_watch  # noqa: E402

QUEUE = sweep.ROOT / '.local/queue'
PENDING, RUNNING, DONE, BIN = (QUEUE / d for d in ('pending', 'running', 'done', 'bin'))


def snapshot_binary(path):
    digest = hashlib.sha1(Path(path).read_bytes()).hexdigest()[:12]
    copy = BIN / digest
    if not copy.exists():
        shutil.copy2(path, copy)
    return copy


def add(a):
    for d in (PENDING, BIN):
        d.mkdir(parents=True, exist_ok=True)
    out = Path(a.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    binary = snapshot_binary(a.binary)
    lo, hi = (int(x) for x in a.seeds.split('-'))
    configs = json.loads(Path(a.configs).read_text())
    stamp = f'{"0" if a.front else "1"}{time.time():.6f}'
    n = 0
    for name, overrides in configs.items():
        for seed in range(lo, hi + 1):
            job = dict(binary=str(binary), name=name, seed=seed, overrides=overrides, size=a.size,
                       minutes=a.minutes, out=str(out), max_herbivores=a.max_herbivores)
            (PENDING / f'{stamp}_{n:04d}_{name}_s{seed}.json').write_text(json.dumps(job))
            n += 1
    print(f'queued {n} jobs -> {out} (binary {binary.name})')


def exec_job(a):
    # Lowest CPU priority: the owner plays the game on this machine while runs go.
    os.nice(19)
    job = json.loads(Path(a.job).read_text())
    sweep.run(job['binary'], job['name'], job['seed'], job['overrides'], job['size'],
              job['minutes'], Path(job['out']), job['max_herbivores'])


def execute(job_file, active):
    # A fresh interpreter per job, so edits to the sweep's parsing apply to the next job.
    try:
        subprocess.run([sys.executable, __file__, 'exec', str(job_file)])
    finally:
        job_file.rename(DONE / job_file.name)
        active.discard(job_file.name)


def serve(a):
    for d in (PENDING, RUNNING, DONE):
        d.mkdir(parents=True, exist_ok=True)
    for orphan in RUNNING.glob('*.json'):
        orphan.rename(PENDING / orphan.name)
    active = set()
    print(f'serving {a.slots} slots from {PENDING}', flush=True)
    while True:
        while len(active) < a.slots and (pending := sorted(PENDING.glob('*.json'))):
            job_file = RUNNING / pending[0].name
            pending[0].rename(job_file)
            active.add(job_file.name)
            threading.Thread(target=execute, args=(job_file, active), daemon=True).start()
        if a.exit_when_empty and not active and not any(PENDING.glob('*.json')):
            return
        time.sleep(2)


def status(_):
    pending = sorted(PENDING.glob('*.json')) if PENDING.exists() else []
    running = sorted(RUNNING.glob('*.json')) if RUNNING.exists() else []
    print(f'{len(pending)} pending, {len(running)} running')
    outs = sorted({json.loads(f.read_text())['out'] for f in running})
    for out in outs:
        names = {f"{j['name']}_s{j['seed']}" for j in map(lambda f: json.loads(f.read_text()), running)
                 if j['out'] == out}
        print(f'{out}:')
        for log in sorted(Path(out, 'live').glob('*.log')):
            if log.stem in names:
                print(sweep_watch.summary(log))


def report(a):
    runs = Path(a.dir, 'runs.jsonl')
    results = [json.loads(line) for line in runs.read_text().splitlines()] if runs.exists() else []
    print(f'{len(results)} finished runs in {a.dir}')
    sweep.report(sorted(results, key=lambda r: (r['config'], r['seed'])))


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest='cmd', required=True)
    s = sub.add_parser('serve')
    s.add_argument('--slots', type=int, default=14)
    s.add_argument('--exit-when-empty', action='store_true')
    s = sub.add_parser('add')
    s.add_argument('--configs', required=True)
    s.add_argument('--seeds', default='1-7')
    s.add_argument('--minutes', type=float, default=20)
    s.add_argument('--size', type=int, default=160)
    s.add_argument('--out', required=True)
    s.add_argument('--binary', default=str(sweep.ROOT / 'build/linux-dev-fast/bin/sim_app'))
    s.add_argument('--max-herbivores', type=int, default=2500)
    s.add_argument('--front', action='store_true')
    sub.add_parser('status')
    s = sub.add_parser('exec')
    s.add_argument('job')
    s = sub.add_parser('report')
    s.add_argument('dir')
    a = ap.parse_args()
    {'serve': serve, 'add': add, 'status': status, 'report': report, 'exec': exec_job}[a.cmd](a)


if __name__ == '__main__':
    main()
