Recommend **paid structural mass with mass-proportional reserve capacity**, initially behind `EVOL_PAID_BODIES=0`. Constants below are proposed model parameters, not measured biological values. Read-only inspection completed; nothing edited, built, or executed beyond file inspection.

1. **State and ownership.** Add `BodyBiomassComponent` in `sim/include/evolution/sim/components/energy.h`: current tissue mass \(B\), adult target \(M\), birth mass \(B_0\). Reserve \(R\) remains `MetabolismComponent::energy`; tissue is unavailable for ordinary metabolism.

   Current `ConfigureMetabolism` sets \(C_A=\max(50,140M)\) ([phenotype_builder.cpp:198](/home/karolito/evolution/sim/src/genetics/phenotype_builder.cpp:198)). Keep that adult capacity, but set:
   \[
   C(B)=C_A B/M.
   \]
   Thus capacity remains proportional to **paid** mass, retaining the existing adult floor.

   In `PhenotypeBuilder::build` (line 550), interpret initial `energy_scale` as \(s=\operatorname{clamp}(scale,0.05,1)\), giving \(B_0=sM\). Under E, derive linear size from \((B/M)^{1/3}\); the independent stage `size_scale` no longer grants physical growth. Add one shared `ApplyPaidBodyState` projection in the builder for initialization and lifecycle updates: inverse mass, morphology/collider dimensions, reach, gut and health limits. Preserve stored energy and health fraction; adult genetic traits remain templates.

2. **Construction and growth.** Recommend tissue density **\(\rho=35\) EU/kg**, construction efficiency **\(\eta=0.8\)**. Adult tissue then holds one-quarter of reserve capacity above the 50-EU floor: a bounded initial addition.

   Replace E-on capacity jumps in `ApplyLifeStage` and `LifecycleUpdateSystem::tick` ([lifecycle_update_system.cpp:24](/home/karolito/evolution/sim/src/lifecycle_update_system.cpp:24)) with paid growth:
   \[
   \Delta B=\min\left([B_*(age)-B]_+,v\,dt,\frac{\eta[R-0.1C]_+}{\rho}\right),
   \]
   \[
   \Delta R=-\rho\Delta B/\eta,\qquad H=\rho\Delta B(1/\eta-1).
   \]
   \(B_*\) interpolates from \(B_0\) to \(M\) by the first reproductive-stage age \(T\); \(v=(M-B_0)/\max(T,dt)\). Missing reproductive stages prohibit reproduction. Growth resumes after food arrives; no tissue shrinkage or resorption in E. Reproduction requires both the age gate and completed tissue growth. The 10% reserve floor prevents construction from immediately emptying the tank.

3. **Parents and founders.** Current offspring reserve transfer is **100% efficient**, with default sexual fill 0.45 and asexual fill 0.40 ([reproduction_system.cpp:44](/home/karolito/evolution/sim/src/reproduction_system.cpp:44), line 306). Preserve that transfer:
   \[
   I=R_{\text{child}}+\rho B_0/\eta.
   \]
   Update `EstimateJuvenileMaxEnergy`, `MakeReproductionEnergyBudget`, `OffspringStartingEnergy`, `AttemptReproduction`, the asexual branch at line 681, and both spawn callbacks. Share the builder’s mass/capacity calculation, including morphology-neutral tuning; cache the complete child budget. Require full funding in both modes. Atomically debit parents and create \(R_{\text{child}},B_0\); failed spawning refunds the debit.

   Update `spawn_founder_creature` and `apply_founder_maturity` ([scenario.cpp:140](/home/karolito/evolution/sim/src/scenario.cpp:140)): founders receive explicitly reported reserve-plus-tissue endowments, including mature founders. Initial endowments belong in opening stocks; later introductions require `ExternalInput`.

4. **Maintenance.** Tissue already costs upkeep: `ComputeBasalMaintenance` uses
   \[
   \max(0.1,0.025M^{0.75})+0.0075\,brain\_cost
   \]
   ([derived_traits.cpp:24](/home/karolito/evolution/sim/src/genetics/derived_traits.cpp:24)). Add no second tissue charge. Retain the fully modified `base_basal_rate`; replace lifecycle’s stage multiplier with \(\operatorname{clamp}((B/M)^{4/3},0.35,1.25)\), following paid mass and linear size. Adult upkeep is unchanged. `MetabolismSystem::tick` ([metabolism_system.cpp:17](/home/karolito/evolution/sim/src/metabolism_system.cpp:17)) remains the sole basal debit; construction heat is separate.

5. **Death and audit.** Extend `residual_stored_energy` and `settle_creature_death` ([creature_death_settlement.cpp:27](/home/karolito/evolution/sim/src/creature_death_settlement.cpp:27)):
   \[
   E_{\text{carcass}}=R+\rho B+G,
   \]
   where \(G\) is existing gut substrate. Omitting \(G\) loses audited energy. Biological death transfers this stock once into D’s carcass; administrative removal exports it. No instant kill payout, second assimilation, or simultaneous `DeathExport`.

   Extend `EnergyStockSnapshot::total_stored`, `capture_legacy_energy_stocks`, and `EnergyAccountingSystem::tick` ([energy_economy.h:41](/home/karolito/evolution/sim/include/evolution/sim/energy_economy.h:41), [energy_economy.cpp:16](/home/karolito/evolution/sim/src/energy_economy.cpp:16), [energy_accounting_system.cpp:10](/home/karolito/evolution/sim/src/energy_accounting_system.cpp:10)). Include living tissue and D’s carcass stock. Growth/birth net loss equals construction heat; death transfer equals zero. Keep D’s gut-nitrogen settlement; E introduces no invented tissue nitrogen.

6. **Overshoot prediction.** Assuming \(s=0.8\), sexual birth cost rises from \(0.36C_A\) to \(0.61C_A\): **72–230 → 122–390 EU** for predators with 200–640-EU capacity. Subsequent growth costs another **12.5–40 EU**. At unchanged food delivery, births per kill fall to \(0.36/0.61=0.59\), and food-limited maturation slows.

   But a 71-EU herbivore gains **17.75 EU** of carcass tissue. At half-full reserve, carcass energy increases 50%; the birth-cost benefit becomes \(0.59\times1.5=0.89\). Including scent’s reported 51% kill increase gives \(1.34\), before handling, decay, and maintenance. **Expect conditional damping, not guaranteed coexistence**; nearly empty prey can reverse the benefit.

7. **Phasing and seconds-scale tests.**

   - **State/accounting primitives:** add scenario switch parsing alongside `EVOL_SCENT` (`scenario_resolution.cpp:452`, environment whitelist:879), biomass and conditional digest support. Fixture prediction: constructing 1 kg debits 43.75 EU, stores 35, dissipates 8.75.
   - **Funded births/growth:** integrate builders, founders and lifecycle. Prediction: a 200-EU adult-template child at \(s=0.8\) costs 122 EU; insufficient funding produces no child or debit. Test starvation-limited growth, maturity gating, timestep partitioning, and failed-spawn rollback.
   - **D integration:** prediction: reserve 10 + tissue 35 + gut 3 produces exactly 48 EU of carcass stock. Test predation, starvation, duplicate destruction, bites and decay.

   Every step preserves E-off execution and checkpoint serialization exactly, including scent-off controls. In `state_digest.cpp:43`, conditionally append new fields; never hash extra zero fields or lengthened flow arrays when E is off. Require same-build baseline checkpoint equality and 1/4-worker parity.

Main risks are juvenile collapse, broken reproduction atomicity, and richer carcasses offsetting slower recruitment. These tests establish accounting correctness; they cannot establish ecological stability.

