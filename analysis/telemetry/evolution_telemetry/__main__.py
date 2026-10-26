from __future__ import annotations

import argparse
import importlib
import sys
from collections.abc import Sequence


COMMANDS = {
    "active-shadow": "active_shadow_comparator",
    "adaptation-harness": "adaptation_harness",
    "analyze-energy": "analyze_energy_flow",
    "analyze-population": "analyze_population",
    "analyze-species": "analyze_species",
    "autonomous-control-matrix": "autonomous_control_matrix",
    "autonomy-control-report": "autonomy_control_report",
    "brain-matrix-analysis": "brain_matrix_analysis",
    "calibrate-closure": "calibrate_closure",
    "check-invariants": "check_invariants",
    "ecology-atlas": "ecology_atlas",
    "generate-report": "generate_report",
    "generational-closure": "generational_closure",
    "inspect-run": "inspect_run",
    "patch-ecology-report": "patch_ecology",
    "patch-validation-matrix": "patch_validation_matrix",
    "quality-loop": "run_quality_loop",
    "selection-atlas": "selection_atlas",
    "selection-matrix": "selection_matrix_runner",
    "shadow-prediction": "shadow_prediction_harness",
    "summarize-matrix": "summarize_matrix",
}


def main(argv: Sequence[str] | None = None) -> int:
    args = list(sys.argv[1:] if argv is None else argv)
    if not args or args[0] in {"-h", "--help"}:
        parser = argparse.ArgumentParser(
            prog="python -m evolution_telemetry",
            description="Telemetry analysis and quality-gate commands.",
        )
        parser.add_argument("command", choices=sorted(COMMANDS))
        parser.print_help()
        return 0 if args else 2

    command = args[0]
    module_name = COMMANDS.get(command)
    if module_name is None:
        print(f"unknown command: {command}", file=sys.stderr)
        print(f"available commands: {', '.join(sorted(COMMANDS))}", file=sys.stderr)
        return 2

    module = importlib.import_module(f"evolution_telemetry.{module_name}")
    sys.argv = [f"evolution_telemetry {command}", *args[1:]]
    return int(module.main())


if __name__ == "__main__":
    raise SystemExit(main())
