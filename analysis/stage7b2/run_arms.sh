#!/usr/bin/env bash
# Stage 7B.2 arm split: plant_community_probe replays (no telemetry), 3 jobs at a time.
# Usage: run_arms.sh OUT_DIR STEPS GROWTH_CALIBRATED [ARMS...]
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$1; steps=$2; g_cal=$3; shift 3
arms=("${@:-carcasses_only calibrated_K_only carcasses_calibrated_K}")
mkdir -p "$out"
jobs=()
for arm in ${arms[@]}; do
  case $arm in
    baseline) c=0; g=0.08 ;;
    carcasses_only) c=1; g=0.08 ;;
    calibrated_K_only) c=0; g=$g_cal ;;
    carcasses_calibrated_K) c=1; g=$g_cal ;;
    *) echo "unknown arm $arm"; exit 1 ;;
  esac
  for seed in 1 2 3; do jobs+=("$arm $c $g $seed"); done
done
printf '%s\n' "${jobs[@]}" | xargs -P 3 -L 1 bash -c '
  arm=$0 c=$1 g=$2 seed=$3
  f='"$out"'/${arm}_s${seed}
  start=$(date +%s.%N)
  EVOL_RAY_PREY_SENSE=1 EVOL_CANOPY_STEALTH=1 EVOL_CARCASSES=$c EVOL_PLANT_GROWTH_SCALE=$g \
  EVOL_GENOME_SEED=$seed EVOL_REPRODUCTION_SEED=$seed \
    ./build/linux-dev-fast/bin/plant_community_probe --seed $seed --steps '"$steps"' --output $f.json > $f.log 2>&1
  echo "wall_s $(echo "$(date +%s.%N) - $start" | bc)" >> $f.log
'
