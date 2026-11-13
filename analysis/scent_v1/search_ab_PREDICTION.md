# Founder search prior A/B (scent off), written before the run, 2026-11-13

Question: does removing the founder no-prey brake and adding a hunger drive to forward output
(EVOL_FOUNDER_SEARCH=1) make hungry predators with nothing in view search, and does that change
predator starvation and persistence?

Setup: ZCjF vs ZCjF + EVOL_FOUNDER_SEARCH=1, seeds 1-14, 20 min, same binary, scent off.

Measured first (3-min, seeds 9-11): idle predators' throttle 0.4-0.85, brake about 0
(baseline: throttle 0, brake 0.3-0.7). Net displacement is still small for some, which may
mean circling.

Predictions:
- Idle-predator median net displacement per 30 s: baseline 0.1-2 m -> 5-20 m with search.
- Predator prey-in-sight share of life, during crashes: rises from 0.04-0.10 toward 0.15-0.25.
- Kills per predator-minute rise early; starvation share of predator deaths falls.
- Persistence is uncertain. More searching raises the attack rate at low prey density, so it
  can deepen overshoot (Fable). Coexistence may not improve, and is not the gate.
- Herbivores share the founder prior: more movement, higher movement cost. Expect slightly more
  herbivore starvation, unless search also finds plants faster.

Reading:
- Displacement unchanged -> the motor or decoding path still blocks movement; inspect turn and
  output blending before scent C.
- Displacement up, but kills not up -> search without a cue is random. Scent C is the next
  step, and the comparison then is scent masked vs unmasked with search on.
