---
name: astra-first-principles-research
description: >-
  Use this skill when delegating hard first-principles mechanism invention,
  mathematical modeling, adversarial red-teaming, or small-N proof-of-concept
  research to GPT-6.2 Astra (`codex-main` / `gpt-6.2-astra`). Do not use for
  routine refactors, git merges, builds, or test sweeps (use GPT-6.2 Sol).
---

# Delegating First-Principles Research to GPT-6.2 Astra

Use **GPT-6.2 Astra** (`providerInstanceId: "codex-main"`, `model: "gpt-6.2-astra"`, `options: {"reasoningEffort": "xhigh"}` or `"max"`) strictly for hard invention, adversarial math, and falsifiable proof-of-concept validation—never for routine production C++ edits, builds, or merges.

## When to Invoke Astra vs. Other Models

- **GPT-6.2 Astra (`xhigh` / `max`)**: Inventing conserved physical laws, closing degenerate exploit loopholes, primal–dual impossibility bounds, dynamical stability / Petri-net siphon proofs, and fast standalone PoCs with matched ablations.
- **GPT-6.2 Sol (`high`)**: Production cleanup, branch merges, CMake builds, `sim_tests`, determinism sweeps, OEE runs, mechanical refactors.
- **Claude Opus**: Surgical production C++ architecture and Godot UI/rendering integration.

## Core Prompting Principles (What Makes Astra Excel)

1. **Hand it failure modes and invariants—never spoon-feed formulas.**
   State the exact counterexamples breaking the current design (e.g., *"64 kg armored body hits the same 12 m/s clamp as a 1 kg runner"*) and the hard physical invariants (zero fitness scores, zero species quotas, zero scripted outcomes, exact energy/matter conservation, fixed 60 Hz $O(1)$ hot path, exact worker-count determinism). Let Astra invent the minimal law.
2. **Require primal–dual adversarial self-attack ("squeeze-the-gap").**
   Ask Astra to attack its own law with an adversarial optimizer (degenerate generalist, cheater mutant, metamerism exploit, Petri-net siphon, or infinite-supply loop) and produce **both** a constructive lower bound (witness) and a certified upper bound (dual/interval proof) rather than heuristic claims.
3. **Mandate fast, isolated, multi-seed empirical falsification.**
   - **Calibration vs. evaluation split:** Tune or derive operating parameters on a single calibration seed, then evaluate on **6+ fresh unseen seeds**.
   - **Load-bearing ablations:** Every emergent claim must be paired with a matched causal ablation that removes the proposed mechanism (e.g., common-motor control, cue equalization, memory-reset, always-lethal contact, instant carcass transfer, open-supply control).
   - **Exact conservation every step:** Check integer or exact residual conservation (0 µJ / 0 g) across every tick/round.
   - **Fast single-command reproduction:** `< 25 s` total runtime using `python3 -B` plus an optional standalone C++20 `-O2 -fopenmp` benchmark for 60 Hz throughput and 1-vs-4 worker digest parity.
4. **Enforce brutal scientific honesty.**
   Explicitly instruct Astra to separate **proven theorems**, **numerical certificates**, and **empirical PoC observations**, and to lead with any prespecified hypothesis that *failed* or regime that proved narrow (including finite-horizon statistical upper bounds on extinction).
5. **Isolate the sandbox so production work can run in parallel.**
   - **Read-only** on `sim/`, `game/`, `tools/`, `CMakeLists.txt`, `build/`, and all existing `analysis/*` folders.
   - Write strictly inside one fresh folder: `/home/karolito/evolution/analysis/<topic>/`.
   - **Forbid `rm` / `rmdir` commands** and commits; require `python3 -B` and in-place overwrites so Astra never stalls on shell-deletion approval prompts or leaves `__pycache__` clutter.
6. **Lean 4 policy (no boilerplate).**
   Allow plain Lean 4 (no Mathlib) *only* for a genuinely subtle algebraic obstruction, aliasing, or no-free-lunch certificate. Explicitly forbid boilerplate ring/log proofs.
7. **Require a drop-in, physics-agnostic C++20 & Godot handoff contract.**
   End every prompt by requiring exact C++20 structs, hot-path complexity, integration hooks into existing contracts (`AffinityBrain` ports, spatial/trail/plume interfaces, 1-to-1 Godot visual mapping), and a 60-second C++ acceptance microcosm ready for Sol/Opus to implement.

## Delegation Prompt Checklist

Before calling `delegate_task` with `gpt-6.2-astra`, verify the brief includes:

- [ ] **Concrete problem & legacy failure modes** (with exact file paths / numbers)
- [ ] **Hard invariants** (no fitness score, exact conservation, $O(1)$ per-tick budget, determinism)
- [ ] **Strict sandbox guardrails** (read-only production tree, single `analysis/<topic>/` output dir, no `rm`/`rmdir`, `python3 -B`, no git commits)
- [ ] **Adversarial red-team requirements** (named traps to try and defeat + primal–dual bounds)
- [ ] **Matched multi-seed PoC + causal ablations** (`>= 6` unseen seeds, `< 25 s` single reproduction command, 1-vs-4 worker C++20 micro-benchmark if 60 Hz hot path matters)
- [ ] **Honesty rule** (report failed criteria and caveats upfront)
- [ ] **Production handoff contract** (C++20 structs + integration table + 60 s acceptance test)

## Evaluating Astra's Result

Treat an Astra deliverable as ready for production wiring when:

1. **Reproduction runs cleanly** in one command (`python3 -B analysis/<topic>/<driver>.py`) with exact conservation residuals and matching 1-vs-4 digests.
2. **Causal ablations separate cleanly** on unseen seeds (even if a stronger secondary hypothesis failed, check whether the core physical law solved the target failure mode without loopholes).
3. **Gaps between PoC and engine are explicit** (e.g., coarse ecological rounds vs. 60 Hz closed loop with `AffinityBrain`), and those gaps are mapped to a fast C++ microcosm test before full-ecosystem rollout.
