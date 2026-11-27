#include "telemetry_internal.h"

namespace evolution::sim {

void TelemetrySystem::MaybeRecordEntitySnapshots(SimulationContext &context,
                                                 std::string_view reason) {
  auto &registry = context.registry();

  // Copy all live state before enqueueing; the writer never touches the registry.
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
    std::optional<LineageComponent> lineage;
    std::optional<BrainComponent> brain;
    std::optional<MorphologyComponent> morphology;
    std::optional<ImmunityComponent> immunity;
    std::optional<InfectionComponent> infection;
    std::optional<ImmuneMemoryComponent> immune_memory;
  };
  struct SnapshotRow {
    std::uint32_t entity_id;
    genetics::GenomeId genome_id;
    std::uint32_t species_id;
    Vec3 position;
    Vec3 velocity;
    double energy;
    double age;
    std::uint32_t stage;
    bool alive;
    CreaturePayloadValues payload;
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
    if (data.lineage.has_value()) {
      payload["lineage"] = lineage_json(*data.lineage);
    }

    return payload;
  };
  const auto copy_component = [&registry]<typename T>(entt::entity entity) -> std::optional<T> {
    if (const auto* value = registry.try_get<T>(entity)) {
      return *value;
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
          copy_component.operator()<LineageComponent>(entity),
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
          EntityId(entity), genome != nullptr ? genome->id : 0, species,
          transform.position,
          kinematics != nullptr ? kinematics->linear_velocity : Vec3{0.0, 0.0, 0.0},
          metabolism.energy, lifecycle != nullptr ? lifecycle->age : metabolism.age,
          lifecycle != nullptr ? lifecycle->stage_index : 0U,
          metabolism.energy > 0.0, std::move(payload)});
    }
  }
  if (rows.empty()) {
    return;
  }
  if (!impl_->enqueue([tick = context.tick_count(), reason = std::string(reason),
                       rows = std::move(rows), creature_payload](Impl& impl) {
    for (const auto& row : rows) {
      auto *stmt = impl.insert_snapshot.get();
      sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
      sqlite3_bind_int64(stmt, 2, row.entity_id);
      BindText(stmt, 3, "creature");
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
      const Json payload = creature_payload(row.payload, tick);
      BindText(stmt, 17, payload.dump());
      impl.insert_snapshot.step("insert entity snapshot");
      ++impl.buffered_writes;
    }
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

} // namespace evolution::sim
