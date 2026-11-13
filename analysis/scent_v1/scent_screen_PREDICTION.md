# Scent screen, written before the run, 2026-11-13

All arms: ZCjF + EVOL_FOUNDER_SEARCH=1 + EVOL_SCENT=1 (trails, air, wind, signals), seeds
1-14, 20 min. Arms:
- S_mask: scent inputs zeroed. The fields still exist and signals still cost energy.
- S_discover: scent inputs present, founder wiring random.
- S_seeded: weak, correctly mapped founder weights.
The no-scent search arm (ZCjF_search in search_ab) is the shared reference.

Predictions:
- S_mask equals ZCjF_search in outcome distribution. Only signal costs differ: random
  outputs 16-17 emit, and selection should cut emission within a few generations.
- S_seeded against S_mask, during predator crashes:
  - predator prey-in-sight share and kills per predator-minute rise;
  - nearest-prey distance falls (A0: trails detectable about 30 m back, plumes about 40 m
    downwind).
  Expect overshoot risk up as well (Fable, Astra).
- S_discover against S_mask: small effect within 20 min. Random weights on 20 inputs give
  noise more than strategy; any effect means selection is finding the inputs.
- Herbivores, seeded: turning away from meat odour lowers predation deaths per herbivore.

Reading:
- No difference seeded against masked: the signal is too weak or too local at these
  constants, or the steering mapping fails. Check per-arm hunt funnel and [scent] audit
  lines.
- Seeded predators kill more but crash harder: scent works, and carcasses or paid bodies
  are needed next.
