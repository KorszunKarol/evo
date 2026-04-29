# Benchmarks

There are currently no maintained C++ benchmark entrypoints.

Do not add one-off diagnostic programs here. A benchmark belongs in this directory
only if it is wired into CMake, documented, repeatable, and useful for product
performance or simulation-health validation. Correctness checks should usually be
tests under `tests/`; ecological validation should usually be a QA profile under
`tools/qa/profiles/` backed by the telemetry package in `analysis/telemetry`.
