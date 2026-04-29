# Tooling

Tooling in this repository is maintained as product or development workflow surface.
Loose one-off scripts should not be added here by default. New tooling should be one
of:

- a documented CLI entrypoint
- a small wrapper around a real module
- a benchmark or diagnostic target under `benchmarks/`
- configuration/profile data for an existing workflow
- a repository, docs, health, Windows, QA, or asset workflow with clear ownership

## Repository Tools

- `tools/repo/branch_audit.sh`: branch divergence summary.
- `tools/repo/stash_audit.sh`: stash inventory and contents summary.
- `tools/repo/salvage_stash.sh`: opt-in stash salvage workflow.

## Health And QA

- `tools/health/project_health.sh`: working-tree, branch, build, and test health summary.
- `tools/qa/run_quality_loop.sh`: canonical headless simulation quality loop.
- `tools/qa/profiles/`: maintained QA profile data.
- `tools/qa/proxy_thresholds/`: shared proxy gate thresholds.

The quality loop calls the telemetry package in `analysis/telemetry`.

## Telemetry Analysis

Telemetry analysis is a Python package, not a pile of standalone scripts:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry --help
```

Common commands:

- `inspect-run`
- `generate-report`
- `check-invariants`
- `quality-loop`
- `ecology-atlas`
- `active-shadow`
- `shadow-prediction`
- `selection-matrix`

See `analysis/telemetry/README.md`.

## Benchmarks And Diagnostics

There are currently no maintained C++ benchmark entrypoints. New benchmarks belong
under `benchmarks/` only if they are wired through CMake, documented, repeatable,
and useful as product performance or simulation-health validation. Correctness
checks should prefer `tests/`; ecological validation should prefer QA profiles.

## Docs

- `tools/docs/bundle_docs.sh`: regenerates the ignored documentation bundle.

Canonical documentation stays under `documentation/`.

## Windows And Dev Helpers

- `tools/windows/`: Windows-native bootstrap, configure, build, and test helpers.
- `tools/tracy_export.sh`: Tracy capture CSV export helper.

## Assets

No asset-generation tool is currently maintained. Add one only when it has a clear
owner, documented inputs/outputs, and a reason not to live in the product asset
pipeline proper.
