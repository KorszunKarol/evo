#!/usr/bin/env bash
set -euo pipefail

BINARY="./build/bin/sim_app"
STEPS=${SWEEP_STEPS:-10800}
OUT_ROOT="output/sweep"
BASE_DIR="$1"

mkdir -p "$OUT_ROOT/$BASE_DIR"

run_config() {
    local name="$1"
    local log="$OUT_ROOT/$BASE_DIR/${name}.log"
    shift
    echo "[sweep] Starting $name (pid=$$)"
    SIM_STEPS=$STEPS \
    SIM_OUTPUT_DIR="$OUT_ROOT/$BASE_DIR/$name" \
    SIM_RUN_ID="$name" \
    SIM_TELEMETRY_SAMPLING_RATE=0.03 \
    "$@" "$BINARY" > "$log" 2>&1
    local rc=$?
    echo "[sweep] Done $name (exit=$rc)"
    return $rc
}

export -f run_config

# Refined configs based on run2 results
# extreme scored 95/100 but population oscillates. 
# Let's find the sweet spot with longer runs.

run_config "tuned_v1" \
    env EVOL_BASAL_SCALE=10 EVOL_PLANT_GROWTH_SCALE=0.3 EVOL_MAX_AGE=120 EVOL_STARTING_ENERGY_FRAC=0.30 EVOL_HERITABLE_DIET=1 &

run_config "tuned_v2" \
    env EVOL_BASAL_SCALE=8 EVOL_PLANT_GROWTH_SCALE=0.35 EVOL_MAX_AGE=140 EVOL_STARTING_ENERGY_FRAC=0.35 EVOL_HERITABLE_DIET=1 &

run_config "tuned_v3" \
    env EVOL_BASAL_SCALE=7 EVOL_PLANT_GROWTH_SCALE=0.4 EVOL_MAX_AGE=160 EVOL_STARTING_ENERGY_FRAC=0.40 EVOL_HERITABLE_DIET=1 &

run_config "tuned_v4" \
    env EVOL_BASAL_SCALE=9 EVOL_PLANT_GROWTH_SCALE=0.3 EVOL_MAX_AGE=130 EVOL_STARTING_ENERGY_FRAC=0.30 EVOL_HERITABLE_DIET=0 &

wait
echo "[sweep] All runs complete"
