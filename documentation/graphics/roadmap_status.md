# Viewer roadmap implementation status

The viewer currently has deterministic scenario startup, multi-time screenshot capture, layered terrain and water shading, shoreline wetness, animated vegetation and organisms, distance visibility bounds, and a warm/cool atmospheric lighting baseline.

The native Windows lane must run `tools/windows/viewer_smoke.ps1` with the release extension before accepting the remaining gates. That run must retain the three scheduled captures and performance log, and record renderer, resolution, GPU, and quality tier alongside them.

Remaining implementation work is tracked against `professional_viewer_roadmap.md`: biome-specific vegetation families and chunk uploads, morphology-specific organism families and LOD animation, minimap and event effects, Forward+ tuning, and 600/1,000 creature profiling.
