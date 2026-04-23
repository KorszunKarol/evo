#!/usr/bin/env python3
from __future__ import annotations

import argparse
import json
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser(description="Aggregate per-preset invariant summaries.")
    parser.add_argument("--matrix-dir", type=Path, required=True)
    parser.add_argument("--out-json", type=Path, required=True)
    args = parser.parse_args()

    presets = []
    for child in sorted(args.matrix_dir.iterdir()):
        if not child.is_dir():
            continue
        inv = child / "invariants.json"
        perf = child / "perf_summary.json"
        proxies = child / "quality_proxies.json"
        if not inv.exists():
            presets.append({
                "preset": child.name,
                "passed": False,
                "error": "missing invariants.json",
            })
            continue
        try:
            payload = json.loads(inv.read_text(encoding="utf-8"))
        except Exception as exc:
            presets.append({
                "preset": child.name,
                "passed": False,
                "error": f"invalid json: {exc}",
            })
            continue
        inv_passed = bool(payload.get("passed", False))
        proxy_passed = bool(payload.get("proxies", {}).get("passed", True))
        if proxies.exists():
            try:
                proxy_payload = json.loads(proxies.read_text(encoding="utf-8"))
                proxy_passed = bool(proxy_payload.get("passed", proxy_passed))
            except Exception:
                proxy_passed = False

        perf_passed = True
        perf_payload = {}
        if perf.exists():
            try:
                perf_payload = json.loads(perf.read_text(encoding="utf-8"))
                perf_passed = bool(perf_payload.get("passed", True))
            except Exception:
                perf_passed = False
        else:
            perf_passed = False

        run_passed = inv_passed and proxy_passed and perf_passed
        presets.append(
            {
                "preset": child.name,
                "passed": run_passed,
                "invariants_passed": inv_passed,
                "proxies_passed": proxy_passed,
                "perf_passed": perf_passed,
                "summary": payload.get("summary", {}),
                "perf": perf_payload,
            }
        )

    failed = [p["preset"] for p in presets if not p.get("passed", False)]
    matrix_payload = {
        "matrix_dir": str(args.matrix_dir),
        "passed": len(failed) == 0,
        "failed_presets": failed,
        "preset_count": len(presets),
        "results": presets,
    }

    args.out_json.parent.mkdir(parents=True, exist_ok=True)
    args.out_json.write_text(json.dumps(matrix_payload, indent=2), encoding="utf-8")

    if failed:
        print("[matrix-summary] FAIL presets=" + ",".join(failed))
        return 2
    print("[matrix-summary] PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
