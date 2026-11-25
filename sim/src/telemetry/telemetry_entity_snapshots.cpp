#include "telemetry_internal.h"

namespace evolution::sim {

void TelemetrySystem::MaybeRecordEntitySnapshots(SimulationContext &context,
                                                 std::string_view reason) {
  auto &registry = context.registry();

  // Copy all live state before enqueueing; the writer never touches the registry.
  struct PatchSnapshotValues {
    EcoPatchId id;
    PatchGrowthFactors sample;
  };
  struct CreaturePayloadValues {
    std::optional<ReproductionComponent> reproduction;
    std::optional<ActuationComponent> actuation;
    std::optional<FitnessComponent> fitness;
    std::optional<EcologicalFitnessLedgerComponent> ledger;
    std::optional<FeedingExperienceComponent> feeding_experience;
    std::optional<HydrationComponent> hydration;
    std::optional<EcologicalTraitComponent> ecology;
    std::optional<PatchStrategyTraitsComponent> patch_strategy;
    std::optional<EcologySignatureComponent> signature;
    std::optional<BrainOptionStateComponent> option_state;
    std::optional<PatchMemoryComponent> patch_memory;
    std::optional<PatchLifeHistoryComponent> life_history;
    std::optional<LineageComponent> lineage;
    std::optional<PatchSnapshotValues> patch;
    std::optional<BrainComponent> brain;
    std::optional<MorphologyComponent> morphology;
    std::optional<ImmunityComponent> immunity;
    std::optional<InfectionComponent> infection;
    std::optional<ImmuneMemoryComponent> immune_memory;
  };
  struct PlantPayloadValues {
    double seed_timer;
    double radius;
    std::uint8_t species_id;
    std::optional<PlantWaterComponent> water;
    std::optional<PlantSpeciesTraits> traits;
    std::optional<PatchSnapshotValues> patch;
    std::optional<PlantGenome> genome;
    double fruit_energy{0.0};
    std::uint8_t death_cause{0};
  };
  struct SnapshotRow {
    std::uint32_t entity_id;
    bool plant;
    genetics::GenomeId genome_id;
    std::uint32_t species_id;
    Vec3 position;
    Vec3 velocity;
    double energy;
    double age;
    std::uint32_t stage;
    bool alive;
    std::variant<CreaturePayloadValues, PlantPayloadValues> payload;
  };
  const auto lineage_json = [](const LineageComponent& lineage) {
    return Json{
        {"lineage_id", lineage.lineage_id},
        {"founder_lineage", lineage.founder_lineage},
        {"parent_lineage_a", lineage.parent_lineage_a},
        {"parent_lineage_b", lineage.parent_lineage_b},
        {"generation", lineage.generation},
    };
  };
  const auto diet_json = [](const EcologicalFitnessLedgerComponent& ledger) {
    return Json{
        {"plant_energy", std::accumulate(ledger.net_resource_energy.begin(),
                                         ledger.net_resource_energy.end(), 0.0)},
        {"prey_energy", ledger.prey_energy_gained},
    };
  };
  const auto complexity_json = [](const CreaturePayloadValues& data) {
    return Json{
        {"brain_modules", data.brain ? data.brain->modules : 0U},
        {"brain_hidden_units", data.brain ? data.brain->hidden_units : 0U},
        {"brain_connections", data.brain ? data.brain->connections : 0U},
        {"body_segments", data.morphology ? static_cast<unsigned>(data.morphology->segment_count) : 0U},
        {"legs", data.morphology ? 2U * data.morphology->leg_pairs : 0U},
    };
  };
  const auto creature_payload = [oee_only = config_.oee_creature_payload, lineage_json, diet_json,
                                 complexity_json](const CreaturePayloadValues& data, std::uint64_t tick) {
    const auto& reproduction = data.reproduction;
    const auto& actuation = data.actuation;
    const auto& fitness = data.fitness;
    const auto& ledger = data.ledger;
    const auto& feeding_experience = data.feeding_experience;
    Json payload;
    if (oee_only) {
      if (ledger.has_value()) {
        payload["diet"] = diet_json(*ledger);
      }
      if (data.brain.has_value() || data.morphology.has_value()) {
        payload["complexity"] = complexity_json(data);
      }
      if (data.lineage.has_value()) {
        payload["lineage"] = lineage_json(*data.lineage);
      }
      return payload;
    }
    const auto& infection = data.infection;
    payload["disease"] = {
        {"infected", infection.has_value()},
        {"load", infection ? infection->load : 0.0},
        {"antigen", infection ? infection->strain.antigen : 0U},
        {"virulence", infection ? infection->strain.virulence : 0.0F},
        {"transmissibility", infection ? infection->strain.transmissibility : 0.0F},
        {"lineage", infection ? infection->strain.lineage : 0ULL},
        {"generation", infection ? infection->strain.generation : 0ULL},
        {"time_infected", infection ? infection->time_infected : 0.0},
        {"memory_count", data.immune_memory ? data.immune_memory->count : 0U},
        {"investment", data.immunity ? data.immunity->investment : 0.0F},
        {"receptors", data.immunity ? data.immunity->receptors : std::array<std::uint32_t, 2>{}},
    };
    if (reproduction.has_value()) {
      payload["repro_timer"] = reproduction->timer;
      payload["repro_threshold"] = reproduction->energy_threshold;
      if (reproduction->reserve_horizon_s >= 0.0) {
        payload["reserve_horizon_s"] = reproduction->reserve_horizon_s;
      }
    }
    if (actuation.has_value()) {
      payload["eat"] = actuation->eat;
      payload["attack"] = actuation->attack;
      payload["impulse_x"] = actuation->impulse_x;
      payload["impulse_z"] = actuation->impulse_z;
    }
    if (fitness.has_value()) {
      payload["offspring_count"] = fitness->offspring_count;
    }
    if (const auto& hydration = data.hydration) {
      payload["hydration"] = {
          {"water", hydration->water},
          {"max_water", hydration->max_water},
          {"fraction",
           hydration->water / std::max(1.0, hydration->max_water)},
          {"dry_time", hydration->dry_time},
          {"time_since_drink", hydration->time_since_drink},
          {"last_drink_amount", hydration->last_drink_amount},
          {"dehydrated", hydration->dehydrated},
          {"last_water_zone", hydration->last_water_zone},
      };
    }
    if (const auto& ecology = data.ecology) {
      payload["ecology_traits"] = {
          {"reach", ecology->reach},
          {"bite_force", ecology->bite_force},
          {"gut_efficiency", ecology->gut_efficiency},
          {"detox_capacity", ecology->detox_capacity},
          {"armor", ecology->armor},
          {"water_mobility", ecology->water_mobility},
          {"movement_efficiency", ecology->movement_efficiency},
          {"sensory_acuity", ecology->sensory_acuity},
          {"niche_width", ecology->niche_width},
          {"resource_specialization", ecology->resource_specialization},
          {"danger_memory_sensitivity", ecology->danger_memory_sensitivity},
          {"grazing_memory_avoidance", ecology->grazing_memory_avoidance},
          {"corpse_nutrient_attraction", ecology->corpse_nutrient_attraction},
          {"traffic_following_bias", ecology->traffic_following_bias},
          {"memory_gradient_following", ecology->memory_gradient_following},
          {"exploration_when_memory_flat",
           ecology->exploration_when_memory_flat},
      };
    }
    if (const auto& patch_strategy = data.patch_strategy) {
      payload["patch_strategy_traits"] = {
          {"patch_memory_sensitivity", patch_strategy->patch_memory_sensitivity},
          {"grazing_avoidance_bias", patch_strategy->grazing_avoidance_bias},
          {"corpse_bloom_attraction", patch_strategy->corpse_bloom_attraction},
          {"danger_avoidance_bias", patch_strategy->danger_avoidance_bias},
          {"traffic_following_bias", patch_strategy->traffic_following_bias},
          {"recovery_gradient_sensitivity", patch_strategy->recovery_gradient_sensitivity},
          {"resource_selectivity", patch_strategy->resource_selectivity},
          {"juvenile_resource_need", patch_strategy->juvenile_resource_need},
          {"offspring_investment_bias", patch_strategy->offspring_investment_bias},
      };
    }
    if (const auto& signature = data.signature) {
      const double event_count = static_cast<double>(
          std::max<std::uint32_t>(1, signature->feeding_events));
      payload["ecology_signature"] = {
          {"grass_energy", signature->grass_energy},
          {"toxic_energy", signature->toxic_energy},
          {"hard_plant_energy", signature->hard_plant_energy},
          {"shoreline_energy", signature->shoreline_energy},
          {"aquatic_energy", signature->aquatic_energy},
          {"toxin_damage_taken", signature->toxin_damage_taken},
          {"thorn_damage_taken", signature->thorn_damage_taken},
          {"time_drinking", signature->time_drinking},
          {"time_dehydrated", signature->time_dehydrated},
          {"time_in_drinkable_water", signature->time_in_drinkable_water},
          {"mean_competition",
           signature->local_competition_accum / event_count},
          {"mean_access", signature->feeding_access_accum / event_count},
          {"feeding_events", signature->feeding_events},
      };
    }
    // Open-endedness telemetry (tools/oee): diet from realised energy and
    // structural complexity of brain and body, per snapshot.
    if (ledger.has_value()) {
      payload["diet"] = diet_json(*ledger);
      // Predation funnel (cumulative); only on creatures that hunted or were hit.
      if (ledger->hunt_target_time > 0.0 || ledger->hits_taken > 0) {
        payload["predation"] = {
            {"target_s", ledger->hunt_target_time},
            {"reach_s", ledger->hunt_reach_time},
            {"intent_in_reach_s", ledger->hunt_intent_in_reach_time},
            {"hits", ledger->hunt_hits},
            {"kills", ledger->hunt_kills},
            {"kill_energy_offered", ledger->kill_energy_offered},
            {"kill_energy_retained", ledger->kill_energy_retained},
            {"hits_taken", ledger->hits_taken},
            {"damage_taken", ledger->predation_damage_taken},
        };
      }
    }
    if (data.brain.has_value() || data.morphology.has_value()) {
      payload["complexity"] = complexity_json(data);
    }
    if (ledger.has_value()) {
      const double event_count = static_cast<double>(
          std::max<std::uint32_t>(1, ledger->feeding_events));
      const double energy_return =
          std::accumulate(ledger->net_resource_energy.begin(),
                          ledger->net_resource_energy.end(), 0.0) +
          ledger->prey_energy_gained - ledger->movement_cost;
      const double damage_burden = ledger->toxin_damage +
                                   ledger->thorn_damage +
                                   ledger->predation_damage_taken;
      const auto dominant_it =
          std::max_element(ledger->net_resource_energy.begin(),
                           ledger->net_resource_energy.end());
      payload["selection"] = {
          {"dominant_resource_bucket",
           static_cast<int>(std::distance(ledger->net_resource_energy.begin(),
                                          dominant_it))},
          {"energy_return", energy_return},
          {"damage_burden", damage_burden},
          {"dehydration_time", ledger->dehydration_time},
          {"water_intake", ledger->water_intake},
          {"drink_events", ledger->drink_events},
          {"successful_feeds",
           feeding_experience.has_value()
               ? feeding_experience->successful_feeds
               : 0U},
          {"recent_successful_feeds_500",
           feeding_experience.has_value()
               ? feeding_experience->recent_successful_feeds(
                     tick, 500)
               : 0U},
          {"mean_competition", ledger->competition_integral / event_count},
          {"matured_offspring", ledger->matured_offspring},
      };
    }
    if (const auto& option_state = data.option_state) {
      payload["brain_options"] = {
          {"current_option", static_cast<int>(option_state->current)},
          {"age_s", option_state->age_s},
          {"strength", option_state->strength},
          {"forage_here", option_state->forage_here},
          {"leave_patch", option_state->leave_patch},
          {"travel_to_memory", option_state->travel_to_memory},
          {"avoid_danger", option_state->avoid_danger},
          {"explore", option_state->explore},
      };
    }
    if (const auto& patch_memory = data.patch_memory) {
      Json slots = Json::array();
      std::uint32_t total_visits = 0;
      auto patch_entropy = [&](std::uint64_t window_ticks) {
        double total = 0.0;
        std::array<double, PatchMemoryComponent::kSlotCount> weights{};
        for (std::size_t i = 0; i < patch_memory->slots.size(); ++i) {
          const auto &slot = patch_memory->slots[i];
          if (slot.patch_id == PlantComponent::kNoPatch ||
              slot.visit_count == 0 ||
              tick < slot.last_visit_tick ||
              tick - slot.last_visit_tick > window_ticks) {
            continue;
          }
          weights[i] = std::max(0.0, slot.last_energy_gain) +
                       static_cast<double>(slot.visit_count) * 1e-3;
          total += weights[i];
        }
        if (total <= 1e-12) {
          return 0.0;
        }
        double entropy = 0.0;
        std::size_t active = 0;
        for (const double weight : weights) {
          if (weight <= 0.0) {
            continue;
          }
          ++active;
          const double p = weight / total;
          entropy -= p * std::log(p);
        }
        return active > 1 ? entropy / std::log(static_cast<double>(active)) : 0.0;
      };
      std::uint32_t dominant_patch_id = PlantComponent::kNoPatch;
      double dominant_patch_weight = -1.0;
      std::uint32_t depleted_revisits = 0;
      std::uint32_t recovered_revisits = 0;
      std::uint32_t danger_entries = 0;
      std::uint32_t active_slots = 0;
      for (const auto &slot : patch_memory->slots) {
        if (slot.patch_id == PlantComponent::kNoPatch ||
            slot.visit_count == 0) {
          continue;
        }
        ++active_slots;
        total_visits += slot.visit_count;
        const double slot_weight = std::max(0.0, slot.last_energy_gain) +
                                   static_cast<double>(slot.visit_count) * 1e-3;
        if (slot_weight > dominant_patch_weight) {
          dominant_patch_weight = slot_weight;
          dominant_patch_id = slot.patch_id;
        }
        depleted_revisits += slot.last_grazing_level > 0.65 ? 1U : 0U;
        recovered_revisits +=
            (slot.last_grazing_level < 0.25 && slot.last_energy_gain > 0.0)
                ? 1U
                : 0U;
        danger_entries += slot.last_hazard_damage > 0.05 ? 1U : 0U;
        slots.push_back({
            {"patch_id", slot.patch_id},
            {"last_visit_tick", slot.last_visit_tick},
            {"last_feed_rate", slot.last_feed_rate},
            {"last_hazard_damage", slot.last_hazard_damage},
            {"last_grazing_level", slot.last_grazing_level},
            {"last_energy_gain", slot.last_energy_gain},
            {"visit_count", slot.visit_count},
        });
      }
      payload["patch_memory"] = {
          {"current_patch_id", patch_memory->current_patch_id},
          {"previous_patch_id", patch_memory->previous_patch_id},
          {"current_patch_entry_tick",
           patch_memory->current_patch_entry_tick},
          {"last_patch_switch_tick", patch_memory->last_patch_switch_tick},
          {"total_visits", total_visits},
          {"slots", slots},
      };
      const double denom = static_cast<double>(std::max<std::uint32_t>(1, active_slots));
      payload["patch_window_metrics"] = {
          {"dominant_patch_id_window",
           dominant_patch_id == PlantComponent::kNoPatch ? 0 : dominant_patch_id},
          {"patch_use_entropy_300", patch_entropy(300)},
          {"patch_use_entropy_1800", patch_entropy(1800)},
          {"depleted_patch_revisit_rate",
           static_cast<double>(depleted_revisits) / denom},
          {"recovered_patch_revisit_rate",
           static_cast<double>(recovered_revisits) / denom},
          {"danger_patch_entry_rate", static_cast<double>(danger_entries) / denom},
      };
    }
    if (data.patch) {
      const auto patch_id = data.patch->id;
      const auto& sample = data.patch->sample;
      payload["patch_ecology"] = {
          {"current_patch_id", patch_id == kInvalidEcoPatchId ? 0 : patch_id},
          {"patch_stage", static_cast<std::uint8_t>(sample.stage)},
          {"patch_food_density", sample.total_biomass},
          {"patch_grazing", sample.grazing_short + sample.grazing_long},
          {"patch_danger", sample.danger},
          {"patch_corpse_nutrients", sample.corpse_nutrients},
          {"patch_moisture", sample.moisture},
      };
      payload["patch_window_metrics"]["corpse_bloom_entry_rate"] =
          sample.corpse_nutrients > 0.20 ? 1.0 : 0.0;
    }
    if (ledger.has_value()) {
      auto resource_entropy = [&]() {
        double total = 0.0;
        for (const double value : ledger->net_resource_energy) {
          total += std::max(0.0, value);
        }
        if (total <= 1e-12) {
          return 0.0;
        }
        double entropy = 0.0;
        std::size_t active = 0;
        for (const double value : ledger->net_resource_energy) {
          const double weight = std::max(0.0, value);
          if (weight <= 0.0) {
            continue;
          }
          ++active;
          const double p = weight / total;
          entropy -= p * std::log(p);
        }
        return active > 1 ? entropy / std::log(static_cast<double>(active)) : 0.0;
      };
      const double food_gain =
          std::accumulate(ledger->net_resource_energy.begin(),
                          ledger->net_resource_energy.end(), 0.0) +
          ledger->prey_energy_gained;
      const double movement_cost = std::max(0.0, ledger->movement_cost);
      payload["patch_window_metrics"]["resource_use_entropy_300"] = resource_entropy();
      payload["patch_window_metrics"]["resource_use_entropy_1800"] = resource_entropy();
      payload["patch_window_metrics"]["food_gain_per_meter_300"] =
          food_gain / std::max(1e-6, movement_cost);
      payload["patch_window_metrics"]["movement_cost_per_food_300"] =
          movement_cost / std::max(1e-6, food_gain);
      payload["patch_window_metrics"]["mature_offspring_count"] =
          ledger->matured_offspring;
    }
    if (const auto& life_history = data.life_history) {
      payload["patch_life_history"] = {
          {"birth_patch_id", life_history->birth_patch_id},
          {"birth_patch_stage", life_history->birth_patch_stage},
          {"birth_patch_food_density", life_history->birth_patch_food_density},
          {"birth_patch_grazing", life_history->birth_patch_grazing},
          {"birth_patch_danger", life_history->birth_patch_danger},
          {"offspring_investment_energy", life_history->offspring_investment_energy},
          {"offspring_survived_to_maturity", life_history->survived_to_maturity},
          {"age_at_maturity", life_history->age_at_maturity},
          {"energy_at_maturity", life_history->energy_at_maturity},
      };
    }
    if (data.lineage.has_value()) {
      payload["lineage"] = lineage_json(*data.lineage);
    }

    return payload;
  };
  const auto plant_payload = [](const PlantPayloadValues& data) {
    Json payload{{"seed_timer", data.seed_timer}, {"radius", data.radius}};
    if (data.patch) {
      const auto patch_id = data.patch->id;
      const auto& sample = data.patch->sample;
      payload["patch_ecology"] = {
          {"patch_id", patch_id == kInvalidEcoPatchId ? 0 : patch_id},
          {"resource_guild", static_cast<std::uint8_t>(data.species_id % kEcoPatchGuildCount)},
          {"patch_stage", static_cast<std::uint8_t>(sample.stage)},
          {"patch_grazing_short", sample.grazing_short},
          {"patch_grazing_long", sample.grazing_long},
          {"patch_moisture", sample.moisture},
          {"patch_nutrient_fast", sample.nutrient_fast},
          {"patch_corpse", sample.corpse_nutrients},
          {"local_biomass_same_guild", sample.guild_biomass},
          {"local_biomass_total", sample.total_biomass},
      };
    }
    if (const auto& water = data.water) {
      payload["plant_water"] = {
          {"availability", water->availability},
          {"stress", water->stress},
          {"growth_multiplier", water->growth_multiplier},
          {"drought_time", water->drought_time},
          {"water_zone", water->water_zone},
      };
    }
    if (data.traits) {
      const auto& traits = *data.traits;
      payload["traits"] = {
          {"energy_density", traits.energy_density},
          {"digestibility", traits.digestibility},
          {"hardness", traits.hardness},
          {"toxicity", traits.toxicity},
          {"height", traits.height},
          {"water_affinity", traits.water_affinity},
          {"handling_time", traits.handling_time},
          {"thorn_damage", traits.thorn_damage},
          {"regrowth_efficiency", traits.regrowth_efficiency},
      };
    }
    payload["death_cause"] = data.death_cause;  // 0 living, 1 depletion, 2 drought.
    if (data.genome) {
      const auto& g = *data.genome;
      payload["genome"] = {
          {"lineage", g.lineage},
          {"generation", g.generation},
          {"seed_provision", g.seed_provision},
          {"fruit_investment", g.fruit_investment},
          {"seed_coat", g.seed_coat},
          {"fruit_energy", data.fruit_energy},
      };
    }

    return payload;
  };
  const auto copy_component = [&registry]<typename T>(entt::entity entity) -> std::optional<T> {
    if (const auto* value = registry.try_get<T>(entity)) {
      return *value;
    }
    return std::nullopt;
  };
  const auto copy_patch = [&context](const Vec3& position, std::uint8_t species_id)
      -> std::optional<PatchSnapshotValues> {
    if (const auto* grid = context.world().eco_patch_grid(); grid != nullptr && grid->enabled()) {
      const auto id = grid->patch_at(position);
      return PatchSnapshotValues{id, grid->sample(id, species_id)};
    }
    return std::nullopt;
  };
  std::vector<SnapshotRow> rows;
  rows.reserve(registry.view<MetabolismComponent>().size());
  {
    auto creature_view =
        registry.view<TransformComponent, MetabolismComponent>();
    for (auto entity : creature_view) {
      const auto &transform = creature_view.get<TransformComponent>(entity);
      const auto &metabolism = creature_view.get<MetabolismComponent>(entity);
      const auto *kinematics = registry.try_get<KinematicsComponent>(entity);
      const auto *genome = registry.try_get<GenomeHandleComponent>(entity);
      const auto *lifecycle = registry.try_get<LifecycleComponent>(entity);
      CreaturePayloadValues payload{
          copy_component.operator()<ReproductionComponent>(entity),
          copy_component.operator()<ActuationComponent>(entity),
          copy_component.operator()<FitnessComponent>(entity),
          copy_component.operator()<EcologicalFitnessLedgerComponent>(entity),
          copy_component.operator()<FeedingExperienceComponent>(entity),
          copy_component.operator()<HydrationComponent>(entity),
          copy_component.operator()<EcologicalTraitComponent>(entity),
          copy_component.operator()<PatchStrategyTraitsComponent>(entity),
          copy_component.operator()<EcologySignatureComponent>(entity),
          copy_component.operator()<BrainOptionStateComponent>(entity),
          copy_component.operator()<PatchMemoryComponent>(entity),
          copy_component.operator()<PatchLifeHistoryComponent>(entity),
          copy_component.operator()<LineageComponent>(entity),
          copy_patch(transform.position, 0),
          copy_component.operator()<BrainComponent>(entity),
          copy_component.operator()<MorphologyComponent>(entity),
          copy_component.operator()<ImmunityComponent>(entity),
          copy_component.operator()<InfectionComponent>(entity),
          copy_component.operator()<ImmuneMemoryComponent>(entity)};
      // Species from the live species index (was a literal 0, so every creature
      // snapshot reported one species and snapshot-based diversity read zero).
      const auto* species_index = context.world().species_index_system();
      const SpeciesId species =
          (genome != nullptr && species_index != nullptr) ? species_index->get_species(genome->id) : 0;
      rows.push_back(SnapshotRow{
          EntityId(entity), false, genome != nullptr ? genome->id : 0, species,
          transform.position,
          kinematics != nullptr ? kinematics->linear_velocity : Vec3{0.0, 0.0, 0.0},
          metabolism.energy, lifecycle != nullptr ? lifecycle->age : metabolism.age,
          lifecycle != nullptr ? lifecycle->stage_index : 0U,
          metabolism.energy > 0.0, std::move(payload)});
    }

    auto plant_view = registry.view<TransformComponent, PlantComponent>();
    for (auto entity : plant_view) {
      if (config_.profile != TelemetryProfile::Forensic &&
          !ShouldCaptureSample(config_.plant_snapshot_sample_rate,
                               EntityId(entity))) {
        continue;
      }

      const auto &transform = plant_view.get<TransformComponent>(entity);
      const auto &plant = plant_view.get<PlantComponent>(entity);
      PlantPayloadValues payload{
          plant.seed_timer, plant.radius, plant.species_id,
          copy_component.operator()<PlantWaterComponent>(entity), std::nullopt,
          copy_patch(transform.position, plant.species_id)};
      if (const auto* species = context.world().plant_species_registry()) {
        payload.traits = plant_ecology_traits(registry, entity, species->get(plant.species_id));
      }
      payload.genome = copy_component.operator()<PlantGenome>(entity);
      payload.death_cause = plant.death_cause;
      if (const auto* own = registry.try_get<PlantTraitsComponent>(entity)) {
        payload.fruit_energy = own->fruit_energy;
      }
      rows.push_back(SnapshotRow{
          EntityId(entity), true, 0, plant.species_id, transform.position,
          Vec3{0.0, 0.0, 0.0}, plant.energy, plant.age_seconds, 0, plant.alive, std::move(payload)});
    }
  }
  if (rows.empty()) {
    return;
  }
  if (!impl_->enqueue([tick = context.tick_count(), reason = std::string(reason),
                       rows = std::move(rows), creature_payload, plant_payload](Impl& impl) {
    for (const auto& row : rows) {
      auto *stmt = impl.insert_snapshot.get();
      sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
      sqlite3_bind_int64(stmt, 2, row.entity_id);
      BindText(stmt, 3, row.plant ? "plant" : "creature");
      sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(row.genome_id));
      sqlite3_bind_int64(stmt, 5, row.species_id);
      BindReal(stmt, 6, row.position.x);
      BindReal(stmt, 7, row.position.y);
      BindReal(stmt, 8, row.position.z);
      BindReal(stmt, 9, row.velocity.x);
      BindReal(stmt, 10, row.velocity.y);
      BindReal(stmt, 11, row.velocity.z);
      BindReal(stmt, 12, row.energy);
      BindReal(stmt, 13, row.age);
      sqlite3_bind_int64(stmt, 14, row.stage);
      sqlite3_bind_int(stmt, 15, BoolInt(row.alive));
      BindText(stmt, 16, reason);
      // Construct one JSON tree at a time, after all live-state reads have ended.
      const Json payload = row.plant
          ? plant_payload(std::get<PlantPayloadValues>(row.payload))
          : creature_payload(std::get<CreaturePayloadValues>(row.payload), tick);
      BindText(stmt, 17, payload.dump());
      impl.insert_snapshot.step("insert entity snapshot");
      ++impl.buffered_writes;
    }
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

} // namespace evolution::sim
