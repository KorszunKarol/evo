#!/usr/bin/env python3
"""Persistent frozen-world look development, from WSL.

    tools/look/lookdev.py record-world default --warmup 12
    tools/look/lookdev.py start --tier both
    tools/look/lookdev.py render experiment --tier both --quality high
    tools/look/lookdev.py perf budget --tier forward --perf-frames 300
    tools/look/lookdev.py stop --tier both

Worlds and outputs stay in .local/look; Forward+ uses C:\\dev\\evolution-look.
"""
from __future__ import annotations

import argparse
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import struct
import sys
import time
import uuid

import numpy as np
from PIL import Image
from scipy import ndimage

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bench
import metrics

ROOT = bench.ROOT
BASE = ROOT / '.local/look'
STAGE = Path('/mnt/c/dev/evolution-look')
EXCLUDED = {'.godot', '.git'}
# Changes the running server cannot hot-reload (scripts, scenes, native code, meshes).
RESTART_SUFFIXES = ('.gd', '.tscn', '.tres', '.gdextension', '.dll', '.glb', '.gltf', '.obj')


def write_json(path: Path, value: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix('.tmp')
    tmp.write_text(json.dumps(value, indent=1) + '\n')
    tmp.replace(path)


def read_json(path: Path) -> dict:
    return json.loads(path.read_text()) if path.exists() else {}


def source_hashes() -> dict:
    cache_path = BASE / 'source-cache.json'
    cache = read_json(cache_path)
    current = {}
    for directory, dirs, files in os.walk(ROOT / 'game'):
        dirs[:] = [d for d in dirs if d not in EXCLUDED]
        for name in files:
            path = Path(directory) / name
            if path.suffix in {'.so', '.ilk', '.pdb'}:
                continue
            rel = path.relative_to(ROOT / 'game').as_posix()
            stat = path.stat()
            stamp = [stat.st_mtime_ns, stat.st_size]
            old = cache.get(rel, {})
            digest = old.get('hash') if old.get('stamp') == stamp else hashlib.sha256(path.read_bytes()).hexdigest()
            current[rel] = {'stamp': stamp, 'hash': digest}
    write_json(cache_path, current)
    return {rel: entry['hash'] for rel, entry in current.items()}


def windows_env(env: dict, paths: list[str]) -> dict:
    result = dict(env)
    names = [key + ('/p' if key in paths else '') for key in env if key.startswith('EVOL_')]
    result['WSLENV'] = ':'.join(filter(None, [os.environ.get('WSLENV', ''), *names]))
    return result


class Server:
    def __init__(self, tier: str):
        self.tier = tier
        self.local = BASE / 'server' / tier
        self.queue = self.local if tier == 'compat' else STAGE / 'server'
        self.local.mkdir(parents=True, exist_ok=True)
        self.queue.mkdir(parents=True, exist_ok=True)
        self.state_path = self.local / 'state.json'

    def ready(self) -> dict:
        ready = read_json(self.queue / 'ready.json')
        pid = int(ready.get('pid', 0))
        if not pid:
            return {}
        if self.tier == 'compat':
            try:
                os.kill(pid, 0)
            except ProcessLookupError:
                return {}
            command = Path(f"/proc/{pid}/cmdline").read_bytes()
            if b"res://tools/lookdev/LookServer.tscn" not in command:
                return {}
        else:
            check = subprocess.run(['tasklist.exe', '/FI', f'PID eq {pid}', '/FO', 'CSV', '/NH'],
                                   capture_output=True, text=True, errors="replace")
            if f'"{pid}"' not in check.stdout or "Godot" not in check.stdout:
                return {}
        return ready

    def stop(self) -> None:
        ready = self.ready()
        if ready:
            pid = int(ready['pid'])
            if self.tier == 'compat':
                os.kill(pid, signal.SIGTERM)
            else:
                subprocess.run(['taskkill.exe', '/PID', str(pid), '/T', '/F'], check=True, capture_output=True)
            deadline = time.monotonic() + 10
            while self.ready() and time.monotonic() < deadline:
                time.sleep(.1)
            if self.ready():
                raise RuntimeError(f'{self.tier}: process {pid} did not stop')
        (self.queue / 'ready.json').unlink(missing_ok=True)

    def sync(self, hashes: dict) -> tuple[list[str], bool]:
        state = read_json(self.state_path)
        old = state.get('sources', {})
        changed = [p for p, digest in hashes.items() if old.get(p) != digest]
        removed = sorted(set(old) - set(hashes))
        if self.tier == 'forward':
            (STAGE / 'game').mkdir(parents=True, exist_ok=True)
            stage_missing = not (STAGE / 'game/project.godot').exists() or not (STAGE / 'game/scenes/Main.tscn').exists()
            initial = not state.get('staged') or stage_missing
            command = ['rsync', '-a', '--exclude=.godot', '--exclude=*.so', '--exclude=*.ilk', '--exclude=*.pdb']
            if initial:
                subprocess.run([*command, str(ROOT / 'game') + '/', str(STAGE / 'game') + '/'], check=True)
            elif changed:
                subprocess.run([*command, '--from0', '--files-from=-', str(ROOT / 'game') + '/',
                                str(STAGE / 'game') + '/'], input=b'\0'.join(p.encode() for p in changed) + b'\0', check=True)
            for rel in removed:
                (STAGE / 'game' / rel).unlink(missing_ok=True)
            release = STAGE / 'game/addons/evolution_sim/evolution_sim.windows.template_release.x86_64.dll'
            debug = release.with_name('evolution_sim.windows.template_debug.x86_64.dll')
            if release.exists() and (initial or release.name in [Path(p).name for p in changed]):
                shutil.copy2(release, debug)
            (STAGE / 'look_server.bat').write_bytes((ROOT / 'tools/windows/look_server.bat').read_bytes().replace(b'\r\n', b'\n').replace(b'\n', b'\r\n'))
            # Scripts and imported assets (anything with a .import sidecar) need
            # Godot's import pass; shaders and presets reload live.
            reimport = any(p.endswith('.gd') or (ROOT / 'game' / (p + '.import')).exists() for p in changed)
            if initial or reimport:
                with (STAGE / 'import.log').open('w') as log:
                    subprocess.run(['cmd.exe', '/d', '/c', r'C:\dev\evolution-look\look_server.bat', 'import'],
                                   cwd='/mnt/c', stdout=log, stderr=subprocess.STDOUT, check=True, timeout=300)
            state['staged'] = True
        state['sources'] = hashes
        write_json(self.state_path, state)
        return changed, bool(removed or any(p.endswith(RESTART_SUFFIXES) for p in changed))

    def start(self, world: Path, hashes: dict) -> list[str]:
        was_ready = self.ready()
        state = read_json(self.state_path)
        world_hash = hashlib.sha256(world.read_bytes()).hexdigest()
        previous = state.get('sources', {})
        restart = bool(set(previous) - set(hashes)) or any(
            previous.get(p) != digest and p.endswith(RESTART_SUFFIXES)
            for p, digest in hashes.items())
        if was_ready and (restart or state.get('world_hash') != world_hash):
            self.stop()
            was_ready = {}
        changed, _ = self.sync(hashes)
        if was_ready:
            return changed
        (self.queue / 'requests').mkdir(exist_ok=True)
        (self.queue / 'ready.json').unlink(missing_ok=True)
        # A request left by an interrupted client must not run on the new process.
        for request in (self.queue / 'requests').glob('*.json'):
            request.unlink()
        env = dict(os.environ, EVOL_LOOK_SERVER_DIR=str(self.queue), EVOL_LOOK_WORLD=str(world))
        if self.tier == 'compat':
            env['MESA_D3D12_DEFAULT_ADAPTER_NAME'] = 'NVIDIA'
            env.pop('LIBGL_ALWAYS_SOFTWARE', None)
            with (self.local / 'import.log').open('w') as log:
                subprocess.run([str(bench.GODOT), '--headless', '--path', str(ROOT / 'game'), '--import'],
                               stdout=log, stderr=subprocess.STDOUT, check=True, timeout=300)
            cmd = [str(bench.GODOT), '--path', str(ROOT / 'game'), '--display-driver', 'x11',
                   '--rendering-driver', 'opengl3', '--rendering-method', 'gl_compatibility',
                   '--resolution', '1280x720', '--disable-vsync', '--log-file', str(self.queue / 'engine.log'),
                   'res://tools/lookdev/LookServer.tscn']
        else:
            staged_world = STAGE / 'world.bin'
            shutil.copy2(world, staged_world)
            env['EVOL_LOOK_WORLD'] = str(staged_world)
            env = windows_env(env, ['EVOL_LOOK_SERVER_DIR', 'EVOL_LOOK_WORLD'])
            cmd = ['cmd.exe', '/d', '/c', r'C:\dev\evolution-look\look_server.bat']
        started = time.monotonic()
        with (self.local / 'launcher.log').open('w') as log:
            process = subprocess.Popen(cmd, env=env, cwd='/mnt/c' if self.tier == 'forward' else ROOT,
                                       stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
        deadline = started + 120
        while time.monotonic() < deadline:
            if self.ready():
                state = read_json(self.state_path)
                state.update(world=str(world), world_hash=world_hash, start_seconds=time.monotonic() - started)
                write_json(self.state_path, state)
                print(f'{self.tier}: ready in {state["start_seconds"]:.2f}s', flush=True)
                return []
            if process.poll() is not None:
                raise RuntimeError(f'{self.tier}: launch exited {process.returncode}; see {self.local / "launcher.log"}')
            time.sleep(.05)
        raise TimeoutError(f'{self.tier}: ready timeout; see {self.queue / "engine.log"}')

    def request(self, request: dict, target: Path, timeout: float) -> dict:
        request = dict(request, id=uuid.uuid4().hex, submitted_ms=time.time() * 1000.)
        output = self.queue / 'out' / request['id']
        submitted = time.monotonic()
        request_file = self.queue / 'requests' / (request['id'] + '.json')
        write_json(request_file, request)
        pickup_ms = None
        deadline = time.monotonic() + timeout
        next_health_check = time.monotonic() + 2
        while not (output / 'done.json').exists():
            if time.monotonic() >= next_health_check:
                if not self.ready():
                    raise RuntimeError(f'{self.tier}: server stopped during request; see {self.queue / "engine.log"}')
                next_health_check = time.monotonic() + 2
            if pickup_ms is None and not request_file.exists():
                pickup_ms = (time.monotonic() - submitted) * 1000
            if time.monotonic() >= deadline:
                raise TimeoutError(f'{self.tier}: request timed out: {output}')
            time.sleep(.02)
        done = read_json(output / 'done.json')
        done['reload'] = request.get('reload', [])
        done['reimport'] = request.get('reimport', [])
        done['pickup_ms'] = pickup_ms if pickup_ms is not None else (time.monotonic() - submitted) * 1000
        write_json(output / 'done.json', done)
        shutil.copytree(output, target, dirs_exist_ok=True)
        shutil.rmtree(output)
        raw = list(target.rglob("*.rgb"))
        if raw:
            with ThreadPoolExecutor(max_workers=min(4, os.cpu_count() or 1)) as pool:
                list(pool.map(encode_frame, raw))
        return done


def encode_frame(path: Path) -> None:
    data = path.read_bytes()
    if len(data) < 8:
        raise ValueError(f'invalid raw frame: {path}')
    width, height = struct.unpack('<II', data[:8])
    if not (0 < width <= 3840 and 0 < height <= 2160) or len(data) != 8 + width * height * 3:
        raise ValueError(f'invalid raw frame: {path}')
    Image.frombytes('RGB', (width, height), data[8:]).save(path.with_suffix('.png'), compress_level=1)
    path.unlink()


def analyse_cell(paths: tuple[str, str]) -> tuple[dict, list[float]]:
    beauty, mask = map(Path, paths)
    rgb = metrics.load_rgb(beauty)
    lum = metrics.luma(rgb)
    percentiles = np.percentile(lum, [5, 50, 95])
    hist, _ = np.histogram(lum, bins=32, range=(0., 1.))
    share = hist / lum.size
    cell = {'value': dict(mean=float(lum.mean()), p05=float(percentiles[0]), p50=float(percentiles[1]),
                          p95=float(percentiles[2]), std=float(lum.std()), crushed_share=float(share[:2].sum()),
                          blown_share=float(share[-2:].sum()), middle_share=float(share[10:22].sum()),
                          dynamic_range=float(percentiles[2] - percentiles[0]))}
    contrasts = []
    if mask.exists():
        with Image.open(mask) as image:
            mask_rgb = np.asarray(image.convert('RGB'))
        if mask_rgb.shape != rgb.shape:
            raise ValueError(f'mask and beauty dimensions differ: {mask}')
        labels, _ = ndimage.label(mask_rgb.max(axis=2) > 127)
        sizes = np.bincount(labels.ravel())
        for label, bounds in enumerate(ndimage.find_objects(labels), start=1):
            if bounds is None or sizes[label] < metrics.MIN_CREATURE_PIXELS:
                continue
            # sample_ring's largest dilation is radius-2=14, with 4-connectivity.
            ys, xs = bounds
            crop = (slice(max(0, ys.start - 14), min(lum.shape[0], ys.stop + 14)),
                    slice(max(0, xs.start - 14), min(lum.shape[1], xs.stop + 14)))
            blob = labels[crop] == label
            local_lum = lum[crop]
            rings = []
            for dilation in (2, 6, 14):
                ring = ndimage.binary_dilation(blob, iterations=dilation) & ~blob
                if ring.any():
                    rings.append(float(np.median(local_lum[ring])))
            weights = metrics.CONTRAST_WEIGHTS[:len(rings)]
            background = float(np.dot(rings, weights / weights.sum())) if rings else float(np.median(lum))
            contrasts.append(metrics.weber(float(np.median(local_lum[blob])), background))
        cell['readability'] = {'n': len(contrasts), 'median': float(np.median(contrasts)) if contrasts else None,
                               'p10': float(np.percentile(contrasts, 10)) if contrasts else None}
    return cell, contrasts


def analyse(run: Path, phases: list[str], shots: list[str]) -> dict:
    timings = read_json(run / 'timings.json')
    report = {'renderer': timings.get('renderer'), 'adapter': timings.get('adapter'), 'phases': {}, 'cells': {}}
    keys = [(phase, shot) for phase in phases for shot in shots if (run / phase / f'{shot}.png').exists()]
    paths = [(str(run / p / f'{s}.png'), str(run / p / 'mask' / f'{s}.png')) for p, s in keys]
    with ProcessPoolExecutor(max_workers=min(4, os.cpu_count() or 1)) as pool:
        results = list(pool.map(analyse_cell, paths))
    phase_values = {phase: [] for phase in phases}
    for (phase, shot), (cell, contrasts) in zip(keys, results):
        cell['timing'] = timings.get('shots', {}).get(f'{phase}/{shot}', {})
        report['cells'][f'{phase}/{shot}'] = cell
        phase_values[phase].extend(contrasts)
    for phase, values in phase_values.items():
        report['phases'][phase] = {'creatures': len(values), 'median': float(np.median(values)) if values else None,
                                   'p10': float(np.percentile(values, 10)) if values else None,
                                   'gpu_p50_max': max((report['cells'].get(f'{phase}/{s}', {}).get('timing', {}).get('gpu_p50', 0.) for s in shots), default=0.)}
    return report


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest='command', required=True)
    record = sub.add_parser('record-world')
    record.add_argument('name')
    record.add_argument('--warmup', type=float, default=12.)
    for command in ('start', 'stop', 'status', 'render', 'perf'):
        p = sub.add_parser(command)
        p.add_argument('--tier', choices=['compat', 'forward', 'both'], default='both')
        if command in ('start', 'render', 'perf'):
            p.add_argument('--world', default='default')
        if command in ('render', 'perf'):
            p.add_argument('run')
            p.add_argument('--phases', default=','.join(bench.PHASES))
            p.add_argument('--shots', default=','.join(bench.SHOTS))
            p.add_argument('--quality', choices=['low', 'high', 'ultra'], default='high')
            p.add_argument('--preview', action='store_true')
            p.add_argument('--perf-frames', type=int, default=300 if command == 'perf' else 1)
            p.add_argument('--settle-frames', type=int, default=1)
            p.add_argument('--env', action='append', default=[])
            p.add_argument('--timeout', type=float, default=300.)
    args = parser.parse_args(argv)
    for name in [getattr(args, 'name', ''), getattr(args, 'world', ''), getattr(args, 'run', '')]:
        if name and not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_.-]*', name):
            parser.error('names must contain only letters, digits, dots, underscores and hyphens')
    BASE.mkdir(parents=True, exist_ok=True)
    if args.command == 'record-world':
        world = BASE / 'worlds' / (args.name + '.bin')
        world.parent.mkdir(exist_ok=True)
        recording = world.with_suffix('.recording.bin')
        recording.unlink(missing_ok=True)
        env = dict(os.environ, EVOL_LOOK_RECORD=str(recording), EVOL_CAPTURE_WARMUP=str(args.warmup),
                   MESA_D3D12_DEFAULT_ADAPTER_NAME='NVIDIA')
        env.pop('LIBGL_ALWAYS_SOFTWARE', None)
        with world.with_suffix('.log').open('w') as log:
            subprocess.run([str(bench.GODOT), '--headless', '--path', str(ROOT / 'game'), '--import'],
                           env=env, stdout=log, stderr=subprocess.STDOUT, timeout=300, check=True)
            subprocess.run([str(bench.GODOT), '--path', str(ROOT / 'game'), '--display-driver', 'x11',
                            '--rendering-driver', 'opengl3', '--rendering-method', 'gl_compatibility',
                            '--disable-vsync', 'res://tools/lookdev/RecordWorld.tscn'], env=env,
                           stdout=log, stderr=subprocess.STDOUT, timeout=300, check=True)
        if not recording.exists():
            raise RuntimeError(f'recorder produced no world; see {world.with_suffix(".log")}')
        recording.replace(world)
        for line in world.with_suffix(".log").read_text(errors="replace").splitlines():
            if "WARNING:" in line:
                print(line, file=sys.stderr)
        print(world)
        return 0
    servers = [Server(tier) for tier in (['compat', 'forward'] if args.tier == 'both' else [args.tier])]
    if args.command in ('status', 'stop'):
        for server in servers:
            if args.command == 'stop':
                server.stop()
            else:
                print(server.tier, json.dumps(server.ready() or {'status': 'stopped'}))
        return 0
    world = BASE / 'worlds' / (args.world + '.bin')
    if not world.exists():
        raise FileNotFoundError(f'{world}: run record-world {args.world} first')
    started = time.monotonic()
    hashes = source_hashes()
    with ThreadPoolExecutor(max_workers=len(servers)) as pool:
        changed = list(pool.map(lambda server: server.start(world, hashes), servers))
    sync_seconds = time.monotonic() - started
    missing_methods = {s.tier: read_json(s.queue / 'ready.json').get('missing_methods', []) for s in servers}
    for tier, missing in missing_methods.items():
        if missing:
            print(f'{tier}: recorded world lacks native methods: {", ".join(missing)}', file=sys.stderr)
    if args.command == 'start':
        return 0
    phases = [v for v in args.phases.split(',') if v]
    shots = [v for v in args.shots.split(',') if v]
    if not phases or not shots or set(phases) - set(bench.PHASES) or set(shots) - set(bench.SHOTS):
        parser.error('unknown or empty phases/shots')
    if args.perf_frames < 1 or args.settle_frames < 1:
        parser.error('perf-frames must be positive; settle-frames must be positive')
    try:
        overrides = dict(item.split('=', 1) for item in args.env)
    except ValueError:
        parser.error('--env requires KEY=VALUE')
    run = BASE / args.run
    if run.exists():
        raise FileExistsError(f'{run}: choose a fresh run name')
    run.mkdir()
    retained = sorted((p for p in BASE.iterdir() if p.is_dir() and (p / 'report.json').exists()
                       and 'tiers' in read_json(p / 'report.json')), key=lambda p: p.stat().st_mtime)
    for old_run in retained[:-29]:
        shutil.rmtree(old_run)
    requests = []
    for paths in changed:
        requests.append({'encoding': 'raw', 'type': args.command, 'phases': phases, 'shots': shots, 'mask': not args.preview,
                         'perf_frames': 1 if args.preview else args.perf_frames, 'settle_frames': args.settle_frames,
                         'resolution': [1920, 1080] if args.command == 'perf' else ([640, 360] if args.preview else [1280, 720]),
                         'quality': args.quality, 'env': overrides,
                         'reload': ['res://' + p for p in paths if p.endswith(('.gdshader', '.gdshaderinc', '.tres'))],
                         'reimport': ['res://' + p for p in paths if p.endswith(('.png', '.jpg', '.webp', '.svg'))]})
    render_started = time.monotonic()
    with ThreadPoolExecutor(max_workers=len(servers)) as pool:
        futures = [pool.submit(s.request, req, run / s.tier, args.timeout) for s, req in zip(servers, requests)]
        completions = [f.result() for f in futures]
    render_seconds = time.monotonic() - render_started
    metric_started = time.monotonic()
    failed = False
    reports = {}
    for server, done in zip(servers, completions):
        target = run / server.tier
        errors = done.get('errors', [])
        if errors or done.get('status') not in ('ok', 'done', 'success'):
            failed = True
            print(f'{server.tier}: request {done.get("id")} failed; reload={done.get("reload", [])}', file=sys.stderr)
            for error in errors:
                print(error, file=sys.stderr)
        if args.command == 'render':
            report = analyse(target, phases, shots)
            reports[server.tier] = report
            write_json(target / 'report.json', report)
            bench.sheet(target, phases, shots, report, f'{args.run} · {server.tier} · {args.quality}')
            for phase, value in report['phases'].items():
                median = "-" if value["median"] is None else f'{value["median"]:.2f}'
                p10 = "-" if value["p10"] is None else f'{value["p10"]:.2f}'
                print(f'{server.tier:7} {phase:7} median={median} p10={p10} n={value["creatures"]} gpu={value["gpu_p50_max"]:.2f} ms')
        else:
            reports[server.tier] = read_json(target / 'timings.json')
            if server.tier == 'forward' and args.quality in ('high', 'ultra'):
                budget = 10.0 if args.quality == 'high' else 14.0
                p95 = max((cell.get('gpu_p95', 0.0) for cell in reports[server.tier].get('shots', {}).values()), default=0.0)
                passed = 0.0 < p95 <= budget
                reports[server.tier]['budget'] = {'gpu_p95_max': p95, 'limit_ms': budget, 'pass': passed}
                failed |= not passed
            print(server.tier, json.dumps(reports[server.tier]))
    if args.command == 'render':
        sheets = [Image.open(run / s.tier / 'sheet.jpg') for s in servers]
        try:
            combined = Image.new('RGB', (sum(im.width for im in sheets), max(im.height for im in sheets)))
            x = 0
            for image in sheets:
                combined.paste(image, (x, 0))
                x += image.width
            combined.save(run / 'sheet.jpg', quality=88)
        finally:
            for image in sheets:
                image.close()
    breakdown = {'sync': sync_seconds, 'render': render_seconds, 'metrics': time.monotonic() - metric_started,
                 'total': time.monotonic() - started}
    write_json(run / 'report.json', {**(next(iter(reports.values())) if len(reports) == 1 else {}),
                                     'tiers': reports, 'wall_seconds': breakdown})
    print(run)
    print('  '.join(f'{key}={value:.3f}s' for key, value in breakdown.items()))
    return 1 if failed else 0


if __name__ == '__main__':
    try:
        sys.exit(main(sys.argv[1:]))
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        print(f'lookdev: {error}', file=sys.stderr)
        sys.exit(1)
