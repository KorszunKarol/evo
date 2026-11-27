#!/usr/bin/env python3
"""Player-view evidence from the real viewer (not the frozen look-dev worlds).

    tools/look/live_capture.py RUN [--ticks 300,1500] [--phases noon,golden] [--quality high]
                                   [--burst 5] [--perf-seconds 20] [--paintover] [--open]

Stages game/ to C:\\dev\\evolution-look\\game, stops the look server (it competes for
the GPU), runs the Windows viewer with EVOL_VIEWER_CAPTURE (LiveCapture.gd) at its
own maximized window size, then measures every capture:

  flicker   burst frames have a paused sim and a still camera, so any change
            between them is renderer instability (aliasing, TAA crawl). Reported
            as % of pixels changing by > 0.06 luminance, plus a heat map.
  crush     % of pixels below 0.045 luminance (black quills, dead shadows).
  value     luminance p2/p50/p98 and mean saturation.
  perf      frame-time and GPU p50/p95/p99 with the sim running at the default
            view; flagged when other Godot processes were running.

--paintover asks Gemini to repaint the first capture round in the Painted World
direction; those become per-view targets in .local/look/live_targets and appear
as an extra column. Outputs: .local/look/live/RUN/{report.json,sheet.jpg}.
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lookdev  # noqa: E402

ROOT = lookdev.ROOT
STAGE = lookdev.STAGE
LOCAL = ROOT / '.local/look/live'
TARGETS = ROOT / '.local/look/live_targets'
GODOT = r'C:\tools\godot\Godot_v4.4.1-stable_win64_console.exe'
FONT = '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf'
LUMA = np.array([0.2126, 0.7152, 0.0722])

# Player distances around the default orbit target: ground detail, the default
# framing, and the whole island in its cloud sea.
VIEWS = [
    {'name': 'creature', 'distance': 1.4, 'pitch': -0.25, 'focus_creature': True},
    {'name': 'close', 'distance': 4.5, 'pitch': -0.42},
    {'name': 'orbit', 'distance': None, 'pitch': None},
    {'name': 'side', 'distance': 12.0, 'pitch': -0.3, 'yaw_offset': 1.9},
    {'name': 'wide', 'distance': 95.0, 'pitch': -0.5},
]


def godot_processes() -> int:
    out = subprocess.run(['powershell.exe', '-NoProfile', '-Command', "(Get-Process -Name 'Godot*' -ErrorAction SilentlyContinue).Count"],
                         capture_output=True, text=True, errors='replace').stdout.strip()
    return int(out) if out.isdigit() else 0


def capture(run: str, args: argparse.Namespace) -> Path:
    server = lookdev.Server('forward')
    if server.ready():
        server.stop()
    server.sync(lookdev.source_hashes())
    out = STAGE / 'live' / run
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    views = [{k: v for k, v in view.items() if v is not None or k == 'pitch'} for view in VIEWS]
    for view in views:
        if view.get('distance') is None:
            view.pop('distance', None)
    views = [v for v in views if v['name'] in args.views]
    plan = {'out': 'C:/dev/evolution-look/live/' + run, 'ticks': args.ticks, 'phases': args.phases,
            'views': views, 'burst': args.burst, 'settle_frames': args.settle, 'perf_seconds': args.perf_seconds,
            'perf_toggles': args.toggles}
    lookdev.write_json(out / 'plan.json', plan)
    others = godot_processes()
    env = lookdev.windows_env(dict(os.environ, EVOL_VIEWER_CAPTURE=str(out / 'plan.json'),
                                   EVOL_VIEWER_QUALITY=args.quality,
                                   EVOL_VIEWER_QUALITY_SET=args.set), ['EVOL_VIEWER_CAPTURE'])
    started = time.monotonic()
    with (out / 'engine.log').open('w') as log:
        subprocess.run(['cmd.exe', '/d', '/c', GODOT, '--path', r'C:\dev\evolution-look\game'], env=env, cwd='/mnt/c',
                       stdout=log, stderr=subprocess.STDOUT, timeout=args.timeout)
    manifest_path = out / 'manifest.json'
    if not manifest_path.exists():
        errors = [l for l in (out / 'engine.log').read_text(errors='replace').splitlines() if 'ERROR' in l][:12]
        raise RuntimeError('viewer exited without a manifest:\n' + '\n'.join(errors))
    manifest = json.loads(manifest_path.read_text())
    manifest['other_godot_processes'] = others
    manifest['wall_seconds'] = time.monotonic() - started
    lookdev.write_json(manifest_path, manifest)
    return out


def win_to_wsl(path: str) -> Path:
    path = path.replace('\\', '/')
    return Path('/mnt/c') / path.split(':', 1)[1].lstrip('/') if ':' in path else Path(path)


def luminance(path: Path) -> np.ndarray:
    return (np.asarray(Image.open(path).convert('RGB')).astype(np.float32) / 255.0) @ LUMA


def measure(frames: list[Path]) -> tuple[dict, np.ndarray]:
    rgb = np.asarray(Image.open(frames[0]).convert('RGB')).astype(np.float32) / 255.0
    lum = rgb @ LUMA
    mx, mn = rgb.max(2), rgb.min(2)
    sat = np.where(mx > 0, (mx - mn) / np.maximum(mx, 1e-6), 0.0)
    heat = np.zeros_like(lum)
    previous = lum
    for path in frames[1:]:
        current = luminance(path)
        heat = np.maximum(heat, np.abs(current - previous))
        previous = current
    p2, p50, p98 = np.percentile(lum, [2, 50, 98])
    return {'flicker_pct': float((heat > 0.06).mean() * 100.0), 'crush_pct': float((lum < 0.045).mean() * 100.0),
            'p2': float(p2), 'p50': float(p50), 'p98': float(p98), 'sat': float(sat.mean())}, heat


def analyse(out: Path) -> dict:
    manifest = json.loads((out / 'manifest.json').read_text())
    cells = {}
    for cap in manifest['captures']:
        frames = [win_to_wsl(f) for f in cap['frames']]
        metrics, heat = measure(frames)
        key = f"t{cap['tick']}_{cap['phase']}_{cap['view']}"
        Image.fromarray(np.clip(heat * 4.0 * 255.0, 0, 255).astype(np.uint8)).save(out / f'{key}_flicker.png')
        cells[key] = {**cap, **metrics, 'beauty': str(frames[0])}
    report = {'perf': manifest.get('perf', {}), 'toggles': manifest.get('toggles', {}), 'size': manifest.get('size'), 'adapter': manifest.get('adapter'),
              'other_godot_processes': manifest.get('other_godot_processes', 0), 'cells': cells}
    lookdev.write_json(out / 'report.json', report)
    return report


def paintover(report: dict) -> None:
    first = min(c['tick'] for c in report['cells'].values())
    src = TARGETS / 'src'
    frames = []
    for cell in report['cells'].values():
        if cell['tick'] != first:
            continue
        path = src / cell['phase'] / f"{cell['view']}.png"
        path.parent.mkdir(parents=True, exist_ok=True)
        Image.open(cell['beauty']).convert('RGB').resize((1536, 864)).save(path)
        frames.append(str(path))
    subprocess.run([sys.executable, str(ROOT / 'tools/look/paintover.py'), str(TARGETS), '--frames', *frames,
                    '--directions', 'painted_world', '--models', 'veo/gemini-3.0-pro-image'], check=True)


def target_for(phase: str, view: str) -> Path | None:
    path = TARGETS / f'painted_world__{phase}_{view}__gemini-3.0-pro-image.png'
    return path if path.exists() else None


def sheet(out: Path, report: dict, run: str) -> Path:
    cells = report['cells']
    rows = sorted({(c['tick'], c['phase']) for c in cells.values()})
    views = [v['name'] for v in VIEWS if any(c['view'] == v['name'] for c in cells.values())]
    with_targets = any(target_for(p, v) for _, p in rows for v in views)
    cw, ch, head = 720, 405, 70
    width = cw * len(views)
    height = head + (ch + 34) * (len(rows) + (1 if with_targets else 0))
    im = Image.new('RGB', (width, height), (18, 18, 20))
    d = ImageDraw.Draw(im)
    big, small = ImageFont.truetype(FONT, 26), ImageFont.truetype(FONT, 18)
    perf = report['perf']
    fm, gm = perf.get('frame_ms', {}), perf.get('gpu_ms', {})
    contention = report['other_godot_processes']
    d.text((12, 8), f"{run} · live viewer {report['size']} · frame p50 {fm.get('p50', 0):.1f} / p95 {fm.get('p95', 0):.1f} ms"
           f" · GPU p50 {gm.get('p50', 0):.1f} ms" + (f" · CONTENDED ({contention} other Godot)" if contention else ''),
           fill=(240, 240, 240), font=big)
    d.text((12, 40), 'inset: flicker heat (still camera, paused sim) · flicker = % px changing > 0.06 · crush = % px < 0.045',
           fill=(170, 170, 170), font=small)
    y = head
    for tick, phase in rows:
        for x, view in enumerate(views):
            cell = cells.get(f't{tick}_{phase}_{view}')
            if cell is None:
                continue
            im.paste(Image.open(cell['beauty']).convert('RGB').resize((cw, ch)), (x * cw, y))
            heat = Image.open(out / f't{tick}_{phase}_{view}_flicker.png').resize((cw // 4, ch // 4))
            im.paste(heat.convert('RGB'), (x * cw + cw - cw // 4 - 6, y + 6))
            bad = cell['flicker_pct'] > 1.0 or cell['crush_pct'] > 1.0
            d.text((x * cw + 8, y + ch + 6), f"t{tick} {phase} {view} · flicker {cell['flicker_pct']:.2f}% · crush "
                   f"{cell['crush_pct']:.2f}% · p50 {cell['p50']:.2f}", fill=(255, 120, 100) if bad else (230, 230, 230), font=small)
        y += ch + 34
    if with_targets:
        phase = rows[0][1]
        for x, view in enumerate(views):
            target = target_for(phase, view)
            if target:
                im.paste(Image.open(target).convert('RGB').resize((cw, ch)), (x * cw, y))
                d.text((x * cw + 8, y + ch + 6), f'TARGET (painted over) {phase} {view}', fill=(140, 220, 255), font=small)
    path = out / 'sheet.jpg'
    im.save(path, quality=88)
    return path


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('run')
    ap.add_argument('--ticks', default='300,1500')
    ap.add_argument('--phases', default='noon,golden')
    ap.add_argument('--quality', default='high', choices=['low', 'high', 'ultra'])
    ap.add_argument('--burst', type=int, default=5)
    ap.add_argument('--views', default=','.join(v['name'] for v in VIEWS), help='subset of views; empty = perf only')
    ap.add_argument('--toggles', default='', help='features to cost by interleaved A/B, e.g. grass,ssao,shadows')
    ap.add_argument('--set', default='', help='quality overrides, e.g. "ssao=false;living_meadow=false"')
    ap.add_argument('--settle', type=int, default=45)
    ap.add_argument('--perf-seconds', type=float, default=20.0)
    ap.add_argument('--timeout', type=float, default=900.0)
    ap.add_argument('--paintover', action='store_true')
    ap.add_argument('--open', action='store_true', help='open the sheet on the Windows desktop')
    args = ap.parse_args(argv)
    args.ticks = [int(t) for t in args.ticks.split(',') if t]
    args.phases = [p for p in args.phases.split(',') if p]
    args.views = [v for v in args.views.split(',') if v]
    args.toggles = [t for t in args.toggles.split(',') if t]
    out = capture(args.run, args)
    report = analyse(out)
    if args.paintover:
        paintover(report)
    path = sheet(out, report, args.run) if report['cells'] else out / 'report.json'
    local = LOCAL / args.run
    local.mkdir(parents=True, exist_ok=True)
    shutil.copy2(out / 'report.json', local / 'report.json')
    if path.suffix == '.jpg':
        shutil.copy2(path, local / 'sheet.jpg')
    perf = report['perf']
    print(f"frame ms {perf.get('frame_ms')} gpu ms {perf.get('gpu_ms')} contended={report['other_godot_processes']}")
    for key, cell in sorted(report['cells'].items()):
        print(f"{key:28} flicker {cell['flicker_pct']:6.2f}%  crush {cell['crush_pct']:5.2f}%  "
              f"p2 {cell['p2']:.2f} p50 {cell['p50']:.2f} p98 {cell['p98']:.2f} sat {cell['sat']:.2f}")
    for name, t in report.get('toggles', {}).items():
        print(f"cost {name:10} {t['cost_ms']:6.2f} ms  (on {t['gpu_on_p50']:.2f} / off {t['gpu_off_p50']:.2f})")
    print(f'sheet: {path}')
    if args.open:
        subprocess.run(['cmd.exe', '/c', 'start', '', str(path).replace('/mnt/c', 'C:').replace('/', '\\')], cwd='/mnt/c')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
