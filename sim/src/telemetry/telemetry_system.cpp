#include "telemetry_internal.h"
#include "evolution/sim/flora_v2_system.h"
#include "evolution/sim/flora_v3_system.h"

namespace evolution::sim {

namespace {

struct EnergyStats {
  std::size_t count{0};
  double mean{0.0};
  double min{0.0};
  double max{0.0};
  double stddev{0.0};
};

[[nodiscard]] EnergyStats ComputeEnergyStats(entt::registry &registry) {
  EnergyStats stats;
  double sum = 0.0;
  double sum_sq = 0.0;
  stats.min = std::numeric_limits<double>::infinity();
  stats.max = -std::numeric_limits<double>::infinity();

  auto view = registry.view<MetabolismComponent>();
  for (auto entity : view) {
    const double energy = view.get<MetabolismComponent>(entity).energy;
    ++stats.count;
    sum += energy;
    sum_sq += energy * energy;
    stats.min = std::min(stats.min, energy);
    stats.max = std::max(stats.max, energy);
  }

  if (stats.count == 0) {
    stats.min = 0.0;
    stats.max = 0.0;
    return stats;
  }

  stats.mean = sum / static_cast<double>(stats.count);
  const double variance =
      std::max(0.0, sum_sq / static_cast<double>(stats.count) - Sq(stats.mean));
  stats.stddev = std::sqrt(variance);
  return stats;
}

[[nodiscard]] std::size_t CountAlivePlants(entt::registry &registry) {
  std::size_t count = 0;
  auto view = registry.view<PlantComponent>();
  for (auto entity : view) {
    if (view.get<PlantComponent>(entity).alive) {
      ++count;
    }
  }
  if (count == 0) {
    if (const auto *flora3 = registry.ctx().find<FloraV3View>();
        flora3 != nullptr && flora3->world != nullptr) {
      count = flora3->world->live_plants();
    } else if (const auto *flora2 = registry.ctx().find<FloraV2View>();
               flora2 != nullptr && flora2->world != nullptr) {
      count = flora2->world->live_plants();
    }
  }
  return count;
}

[[nodiscard]] double TotalFrameMs(const FrameTelemetry &telemetry) {
  double total = 0.0;
  for (const auto &sample : telemetry.system_timings) {
    total += sample.duration_ms;
  }
  return total;
}

[[nodiscard]] bool IsDebugSeverity(std::string_view severity) noexcept {
  return severity == "debug";
}

[[nodiscard]] std::string ScenarioJson(const TelemetryConfig &config) {
  Json j;
  j["schema_version"] = TELEMETRY_SCHEMA_VERSION;
  j["profile"] = to_string(config.profile);
  j["tick_metrics_mode"] = to_string(config.tick_metrics_mode);
  j["system_timing_mode"] = to_string(config.system_timing_mode);
  j["event_mode"] = to_string(config.event_mode);
  j["entity_snapshot_interval_ticks"] = config.entity_snapshot_interval_ticks;
  j["anomaly_snapshots"] = config.anomaly_snapshots;
  j["plant_snapshot_sample_rate"] = config.plant_snapshot_sample_rate;
  j["debug_event_sample_rate"] = config.debug_event_sample_rate;
  j["feeding_event_sample_rate"] = config.feeding_event_sample_rate;
  j["rare_event_competition_threshold"] =
      config.rare_event_competition_threshold;
  j["rare_event_damage_threshold"] = config.rare_event_damage_threshold;
  j["brain_trace_sample_rate"] = config.brain_trace_sample_rate;
  j["movement_trace_sample_rate"] = config.movement_trace_sample_rate;
  j["flush_interval_ticks"] = config.flush_interval_ticks;
  j["max_buffered_events"] = config.max_buffered_events;
  j["runtime_metrics_enabled"] = config.runtime_metrics_enabled;
  if (!config.resolved_scenario_json.empty()) {
    try {
      return Json::parse(config.resolved_scenario_json).dump();
    } catch (const std::exception &e) {
      spdlog::warn("[TelemetrySystem] resolved scenario JSON was invalid: {}", e.what());
    }
  }
  return j.dump();
}

} // namespace

TelemetrySystem::TelemetrySystem(TelemetryConfig config)
    : config_(resolve_telemetry_config(std::move(config))) {
  if (!config_.enabled) {
    return;
  }

  database_path_ = config_.output_dir / config_.run_id / "telemetry.sqlite";
  try {
    std::filesystem::create_directories(database_path_.parent_path());
    impl_ = new Impl();
    impl_->write_batch_limit = config_.max_buffered_events;
    impl_->open(database_path_);

    std::lock_guard db_lock(impl_->db_mutex);
    auto *stmt = impl_->insert_run.get();
    BindText(stmt, 1, config_.run_id);
    sqlite3_bind_int(stmt, 2, static_cast<int>(TELEMETRY_SCHEMA_VERSION));
    BindText(stmt, 3, to_string(config_.profile));
    BindText(stmt, 4, config_.output_dir.string());
    const std::string scenario_json = ScenarioJson(config_);
    BindText(stmt, 5, scenario_json);
    impl_->insert_run.step("insert run");
    ++impl_->buffered_writes;
    if (!config_.resolved_scenario_json.empty()) {
      const auto resolved_path = database_path_.parent_path() / "resolved_scenario.json";
      std::ofstream out(resolved_path);
      out << config_.resolved_scenario_json << '\n';
    }

    spdlog::info("[TelemetrySystem] SQLite telemetry enabled: {}",
                 database_path_.string());
  } catch (const std::exception &e) {
    delete impl_;
    impl_ = nullptr;
    config_.enabled = false;
    HandleError("open telemetry database", e.what());
  }
}

TelemetrySystem::TelemetrySystem(const std::filesystem::path &output_dir,
                                 std::string_view run_id)
    : TelemetrySystem(TelemetryConfig{.output_dir = output_dir,
                                      .run_id = std::string(run_id)}) {}

TelemetrySystem::~TelemetrySystem() {
  try {
    flush();
  } catch (const std::exception &e) {
    spdlog::warn("[TelemetrySystem] flush during destruction failed: {}",
                 e.what());
  }
  delete impl_;
  impl_ = nullptr;
}

// Patch visits for foraging analysis (marginal value theorem): a visit opens when a
// creature is first sampled inside an eco patch and closes when it is sampled in another
// one. Intake is cumulative ingested energy (plants + prey) from the fitness ledger, so the
// exit window gives the gain rate at the moment of leaving. Visits cut short by death or by
// the end of the run are not emitted.
void TelemetrySystem::RecordForagingVisits(SimulationContext &context) {
  if (config_.event_mode == TelemetryCaptureMode::Off ||
      context.tick_count() % kForagingSampleTicks != 0) {
    return;
  }
  const auto *grid = context.world().eco_patch_grid();
  if (grid == nullptr || !grid->enabled()) {
    return;
  }
  constexpr auto kAllPlantGuilds = std::numeric_limits<std::uint8_t>::max();
  const std::uint64_t tick = context.tick_count();
  const double dt = context.fixed_dt();
  const auto *species_index = context.world().species_index_system();
  auto &registry = context.registry();
  auto view = registry.view<TransformComponent, EcologicalFitnessLedgerComponent, DietComponent>();
  for (auto entity : view) {
    const auto id = static_cast<std::uint32_t>(entt::to_integral(entity));
    const auto &ledger = view.get<EcologicalFitnessLedgerComponent>(entity);
    double intake = ledger.prey_energy_gained;
    for (const double gross : ledger.gross_resource_energy) {
      intake += gross;
    }
    const EcoPatchId patch = grid->patch_at(view.get<TransformComponent>(entity).position);
    auto [it, opened] = foraging_visits_.try_emplace(id);
    ForagingVisit &visit = it->second;
    // An entity id reused after a death must not continue the dead creature's visit.
    const bool stale = !opened && visit.seen_tick + kForagingSampleTicks != tick;
    if (!opened && !stale && patch != visit.patch_id && visit.samples > 0) {
      const std::size_t window = std::min<std::size_t>(visit.samples, kForagingExitWindow);
      const double window_start =
          visit.intake_ring[(visit.samples - window) % kForagingExitWindow];
      const double window_s = static_cast<double>(window * kForagingSampleTicks) * dt;
      const double residence_s = static_cast<double>(tick - visit.entry_tick) * dt;
      const auto *genome = registry.try_get<GenomeHandleComponent>(entity);
      const genetics::GenomeId genome_id = genome != nullptr ? genome->id : 0;
      const auto *metabolism = registry.try_get<MetabolismComponent>(entity);
      const double energy_frac =
          metabolism != nullptr ? metabolism->energy / std::max(1e-6, metabolism->max_energy) : 0.0;
      Json payload{{"patch_id", visit.patch_id == kInvalidEcoPatchId ? -1 : static_cast<std::int64_t>(visit.patch_id)},
                   {"next_patch_id", patch == kInvalidEcoPatchId ? -1 : static_cast<std::int64_t>(patch)},
                   {"residence_s", residence_s},
                   {"intake", intake - visit.entry_intake},
                   {"exit_rate", window_s > 0.0 ? (intake - window_start) / window_s : 0.0},
                   {"entry_biomass", visit.entry_biomass},
                   {"exit_biomass", visit.patch_id == kInvalidEcoPatchId
                                        ? 0.0
                                        : grid->sample(visit.patch_id, kAllPlantGuilds).total_biomass},
                   {"energy_frac", energy_frac},
                   {"herbivore", view.get<DietComponent>(entity).type == DietType::Herbivore}};
      record_event(TelemetryEventType::FORAGING_VISIT, tick, context.simulation_time(), id, 0,
                   genome_id,
                   species_index != nullptr ? species_index->get_species(genome_id) : 0,
                   "info", payload.dump());
    }
    if (opened || stale || patch != visit.patch_id) {
      visit = ForagingVisit{};
      visit.patch_id = patch;
      visit.entry_tick = tick;
      visit.entry_intake = intake;
      visit.entry_biomass =
          patch == kInvalidEcoPatchId ? 0.0 : grid->sample(patch, kAllPlantGuilds).total_biomass;
    }
    visit.intake_ring[visit.samples % kForagingExitWindow] = intake;
    ++visit.samples;
    visit.seen_tick = tick;
  }
  if (tick % (kForagingSampleTicks * 200) == 0) {
    std::erase_if(foraging_visits_, [&](const auto &entry) {
      return entry.second.seen_tick != tick;
    });
  }
}

void TelemetrySystem::tick(SimulationContext &context) {
  if (!config_.enabled || impl_ == nullptr) {
    return;
  }

  using Clock = std::chrono::steady_clock;
  using Ms = std::chrono::duration<double, std::milli>;
  const auto telemetry_t0 = Clock::now();

  tick_counter_ = context.tick_count();
  DetectAnomalies(context);
  RecordTick(context);
  RecordDiseaseSummary(context);
  RecordEnergyAccounting(context);
  RecordSystemTimings(context);
  RecordRuntimeMetrics(context);
  RecordReproductionFunnel(context);
  RecordForagingVisits(context);
  if (auto *grid = context.world().eco_patch_grid();
      grid != nullptr && grid->enabled()) {
    const auto& patch_config = grid->config();
    const std::uint64_t interval = std::max<std::uint64_t>(1, patch_config.telemetry_interval_ticks);
    if (context.tick_count() % interval == 0) {
      for (const PatchImpact& impact : grid->last_resolved_impacts()) {
        emit_patch_event(context.simulation_time(), impact);
      }
      std::vector<std::uint32_t> plant_counts(grid->patch_count(), 0);
      std::vector<std::uint32_t> creature_counts(grid->patch_count(), 0);
      auto plant_view = context.registry().view<TransformComponent, PlantComponent>();
      for (auto entity : plant_view) {
        const auto& transform = plant_view.get<TransformComponent>(entity);
        const auto& plant = plant_view.get<PlantComponent>(entity);
        if (!plant.alive) {
          continue;
        }
        const EcoPatchId patch_id = grid->patch_at(transform.position);
        if (patch_id != kInvalidEcoPatchId && patch_id < plant_counts.size()) {
          ++plant_counts[patch_id];
        }
      }
      auto creature_view = context.registry().view<TransformComponent, MetabolismComponent>();
      for (auto entity : creature_view) {
        const auto& transform = creature_view.get<TransformComponent>(entity);
        const EcoPatchId patch_id = grid->patch_at(transform.position);
        if (patch_id != kInvalidEcoPatchId && patch_id < creature_counts.size()) {
          ++creature_counts[patch_id];
        }
      }

      auto rows = grid->collect_telemetry(context.tick_count(),
                                          context.simulation_time(),
                                          std::max<std::uint32_t>(1, patch_config.telemetry_top_patch_count));
      const auto* biome_map = context.world().biome_map();
      const auto* water_map = context.world().water_map();
      const double patch_area = std::max(1e-6, grid->cell_size() * grid->cell_size());
      for (PatchTelemetrySnapshot& row : rows) {
        row.window_id = context.tick_count() / interval;
        if (row.patch_id != kInvalidEcoPatchId && row.patch_id < plant_counts.size()) {
          row.plant_count = plant_counts[row.patch_id];
          row.creature_density = static_cast<double>(creature_counts[row.patch_id]) / patch_area;
        }
        row.recent_visits = row.traffic;
        row.carrying_capacity = patch_config.carrying_capacity_per_patch;
        const Vec3 center = grid->patch_center(row.patch_id);
        if (biome_map != nullptr) {
          row.biome_id = static_cast<std::uint8_t>(biome_map->sample(center.x, center.z));
        }
        if (water_map != nullptr) {
          row.water_zone = static_cast<std::uint8_t>(classify_water_zone(*water_map, center.x, center.z));
        }
        record_patch_snapshot(row);
      }
      grid->clear_interval_counters();
    }
  }

  const bool periodic_snapshot =
      config_.entity_snapshot_interval_ticks > 0 &&
      (context.tick_count() % config_.entity_snapshot_interval_ticks) == 0;
  if (periodic_snapshot) {
    MaybeRecordEntitySnapshots(context, "periodic");
  }
  if (!forced_snapshot_reason_.empty()) {
    MaybeRecordEntitySnapshots(context, forced_snapshot_reason_);
    forced_snapshot_reason_.clear();
  }

  // Periodic persistence belongs to the writer; only explicit flush/shutdown drains.
  if ((context.tick_count() + 1) % config_.flush_interval_ticks == 0) {
    if (!impl_->enqueue([](Impl& impl) { impl.commit_and_restart(); },
                        config_.max_buffered_events)) {
      ++events_dropped_total_;
    }
  }

  if (config_.system_timing_mode != TelemetryCaptureMode::Off) {
    const double wall_ms = Ms(Clock::now() - telemetry_t0).count();
    if (!impl_->enqueue([tick = context.tick_count(), name = name_, wall_ms](Impl& impl) {
      auto *stmt = impl.insert_system_timing.get();
      sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
      sqlite3_bind_int(stmt, 2, static_cast<int>(FramePhase::Accounting));
      BindText(stmt, 3, name);
      BindReal(stmt, 4, wall_ms);
      impl.insert_system_timing.step("insert telemetry self timing");
      ++impl.buffered_writes;
    }, config_.max_buffered_events)) {
      ++events_dropped_total_;
    }
  }

  tick_counter_ = context.tick_count() + 1;
}

void TelemetrySystem::record_completed_frame(std::uint64_t tick, double duration_ms) {
  if (!config_.enabled || impl_ == nullptr ||
      config_.system_timing_mode == TelemetryCaptureMode::Off) {
    return;
  }
  if (!impl_->enqueue([tick, duration_ms](Impl& impl) {
    auto *stmt = impl.insert_frame_timing.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
    BindReal(stmt, 2, duration_ms);
    impl.insert_frame_timing.step("insert completed frame timing");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::record_event(TelemetryEventType type, std::uint64_t tick,
                                   double sim_time, std::uint32_t entity_id,
                                   std::uint32_t related_entity_id,
                                   genetics::GenomeId genome_id,
                                   SpeciesId species_id,
                                   std::string_view severity,
                                   std::string payload_json,
                                   bool sample_already_checked) {
  if (!config_.enabled || impl_ == nullptr ||
      config_.event_mode == TelemetryCaptureMode::Off) {
    ++events_dropped_total_;
    return;
  }
  if (config_.event_mode == TelemetryCaptureMode::Important &&
      IsDebugSeverity(severity)) {
    ++events_dropped_total_;
    return;
  }
  if (!sample_already_checked &&
      config_.event_mode == TelemetryCaptureMode::Sampled &&
      type != TelemetryEventType::FEEDING_EVENT && IsDebugSeverity(severity) &&
      !ShouldCaptureSample(config_.debug_event_sample_rate, entity_id)) {
    // Sampling is an intentional loss and is reported through the same explicit
    // counter as bounded-queue drops so runs cannot silently undercount events.
    ++events_dropped_total_;
    ++events_sampled_out_total_;
    return;
  }

  const std::string severity_copy(severity);
  const std::string type_copy(to_string(type));
  if (!impl_->enqueue([tick,
                  sim_time,
                  type_copy,
                  entity_id,
                  related_entity_id,
                  genome_id,
                  species_id,
                  severity_copy,
                  payload_json = std::move(payload_json)](Impl& impl) {
    impl.write_event(tick, sim_time, type_copy, entity_id, related_entity_id,
                     genome_id, species_id, severity_copy, payload_json);
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
  ++events_written_total_;
}

void TelemetrySystem::emit_spawn(double sim_time, const SpawnEventData &d) {
  Json payload{{"parent_a", d.parent_a},
               {"parent_b", d.parent_b},
               {"asexual", d.asexual},
               {"x", d.x},
               {"z", d.z},
               {"birth_patch_id", d.birth_patch_id},
               {"parent_a_patch_id", d.parent_a_patch_id},
               {"parent_b_patch_id", d.parent_b_patch_id},
               {"birth_patch_stage", d.birth_patch_stage},
               {"birth_patch_food_density", d.birth_patch_food_density},
               {"birth_patch_grazing", d.birth_patch_grazing},
               {"birth_patch_danger", d.birth_patch_danger},
               {"offspring_investment_energy", d.offspring_investment_energy},
               {"lineage_id", d.lineage_id},
               {"founder_lineage", d.founder_lineage},
               {"generation", d.generation}};
  record_event(TelemetryEventType::ENTITY_SPAWN, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, d.species_id, "info",
               payload.dump());
}

void TelemetrySystem::emit_death(double sim_time, const DeathEventData &d) {
  Json payload{{"cause", to_string(d.cause)},
               {"lineage_id", d.lineage_id},
               {"founder_lineage", d.founder_lineage},
               {"generation", d.generation},
               {"diet", d.diet},
               {"life_stage", d.life_stage},
               {"reproduction_allowed", d.reproduction_allowed},
               {"age", d.age},
               {"energy", d.energy},
               {"max_energy", d.max_energy},
               {"offspring_count", d.offspring_count},
               {"successful_feeds", d.successful_feeds},
               {"brain_attributed_successful_feeds", d.brain_attributed_successful_feeds},
               {"net_resource_energy", d.net_resource_energy},
               {"movement_cost", d.movement_cost},
               {"x", d.x},
               {"z", d.z}};
  record_event(TelemetryEventType::ENTITY_DEATH, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, d.species_id, "info",
               payload.dump());
}

bool TelemetrySystem::should_emit_feeding(std::uint32_t actor_id,
                                          double competition_pressure,
                                          double damage) noexcept {
  if (config_.event_mode == TelemetryCaptureMode::Important ||
      config_.event_mode == TelemetryCaptureMode::Off) {
    return false;
  }
  if (config_.event_mode != TelemetryCaptureMode::Sampled) return true;
  const bool rare = competition_pressure >= config_.rare_event_competition_threshold ||
                    damage >= config_.rare_event_damage_threshold;
  if (!rare && !ShouldCaptureSample(config_.feeding_event_sample_rate, actor_id)) {
    ++events_sampled_out_total_;
    return false;
  }
  return true;
}

void TelemetrySystem::emit_feeding(double sim_time, const FeedingEventData &d) {
  emit_feeding(sim_time, d, false);
}

void TelemetrySystem::emit_feeding(double sim_time, const FeedingEventData &d,
                                   bool sample_already_checked) {
  if (config_.event_mode == TelemetryCaptureMode::Important) return;
  if (!sample_already_checked && config_.event_mode == TelemetryCaptureMode::Sampled) {
    if (!should_emit_feeding(d.actor_id, d.local_competition_pressure,
                             d.toxin_damage + d.thorn_damage)) return;
  }

  if (!config_.enabled || impl_ == nullptr ||
      config_.event_mode == TelemetryCaptureMode::Off) {
    ++events_dropped_total_;
    return;
  }
  // Capture values only: the caller may reuse the record or destroy its entity
  // as soon as this call returns. JSON allocation stays on the writer thread.
  if (!impl_->enqueue([tick = tick_counter_, sim_time, d](Impl& impl) {
    Json payload{{"is_carnivore", d.is_carnivore},
                 {"plant_species_id", d.plant_species_id},
                 {"plant_patch_id", d.plant_patch_id},
                 {"eco_patch_id", d.eco_patch_id},
                 {"patch_stage", d.patch_stage},
                 {"resource_guild", d.resource_guild},
                 {"pre_patch_total_biomass", d.pre_patch_total_biomass},
                 {"post_patch_total_biomass", d.post_patch_total_biomass},
                 {"pre_patch_grazing_short", d.pre_patch_grazing_short},
                 {"pre_patch_grazing_long", d.pre_patch_grazing_long},
                 {"pre_patch_corpse", d.pre_patch_corpse},
                 {"pre_patch_danger", d.pre_patch_danger},
                 {"patch_total_biomass", d.patch_total_biomass},
                 {"patch_grazing_short", d.patch_grazing_short},
                 {"patch_grazing_long", d.patch_grazing_long},
                 {"patch_corpse_nutrients", d.patch_corpse_nutrients},
                 {"patch_danger", d.patch_danger},
                 {"patch_moisture", d.patch_moisture},
                 {"patch_recovery_score", d.patch_recovery_score},
                 {"distance_from_birth_patch", d.distance_from_birth_patch},
                 {"distance_from_last_feed_patch", d.distance_from_last_feed_patch},
                 {"energy_transferred", d.energy_transferred},
                 {"feeding_access", d.feeding_access},
                 {"local_competition_pressure", d.local_competition_pressure},
                 {"toxin_damage", d.toxin_damage},
                 {"thorn_damage", d.thorn_damage},
                 {"eat_source", d.eat_source},
                 {"actor_energy_before", d.actor_energy_before},
                 {"target_energy_before", d.target_energy_before},
                 {"x", d.x},
                 {"z", d.z}};
    impl.write_event(tick, sim_time, to_string(TelemetryEventType::FEEDING_EVENT),
                     d.actor_id, d.target_id, d.actor_genome, d.actor_species,
                     "debug", payload.dump());
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
  ++events_written_total_;
}

void TelemetrySystem::emit_drink(double sim_time, const DrinkEventData &d) {
  if (config_.event_mode == TelemetryCaptureMode::Off) {
    return;
  }
  if (config_.event_mode == TelemetryCaptureMode::Sampled &&
      !ShouldCaptureSample(config_.feeding_event_sample_rate, d.entity_id)) {
    return;
  }

  Json payload{{"amount", d.amount},
               {"hydration", d.hydration},
               {"max_hydration", d.max_hydration},
               {"water_zone", static_cast<int>(d.zone)},
               {"depth", d.depth},
               {"shore_distance", d.shore_distance},
               {"x", d.x},
               {"z", d.z}};
  record_event(TelemetryEventType::DRINK_EVENT, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, d.species_id, "info",
               payload.dump());
}

void TelemetrySystem::emit_species_created(double sim_time,
                                           const SpeciesCreatedData &d) {
  Json payload{{"founding_genome", d.founding_genome},
               {"threshold", d.threshold}};
  record_event(TelemetryEventType::SPECIES_CREATED, tick_counter_, sim_time, 0,
               0, d.founding_genome, d.species_id, "info", payload.dump());
}

void TelemetrySystem::emit_species_extinct(double sim_time,
                                           const SpeciesExtinctData &d) {
  Json payload{{"last_population", d.last_population},
               {"lifetime_ticks", d.lifetime_ticks}};
  record_event(TelemetryEventType::SPECIES_EXTINCT, tick_counter_, sim_time, 0,
               0, 0, d.species_id, "warn", payload.dump());
}

void TelemetrySystem::emit_brain_output(double sim_time,
                                        const BrainOutputData &d) {
  if (!ShouldCaptureSample(config_.brain_trace_sample_rate, d.entity_id) &&
      config_.profile != TelemetryProfile::Forensic) {
    return;
  }

  Json payload{{"brain_kind", d.brain_kind},
               {"module_count", d.module_count},
               {"jump", d.jump},
               {"hunger", d.hunger},
               {"energy_frac", d.energy_frac},
               {"speed", d.speed},
               {"raw_impulse_x", d.raw_impulse_x},
               {"raw_impulse_z", d.raw_impulse_z},
               {"raw_turn", d.raw_turn},
               {"raw_throttle", d.raw_throttle},
               {"raw_brake", d.raw_brake},
               {"raw_strafe", d.raw_strafe},
               {"raw_eat", d.raw_eat},
               {"eat_source", d.eat_source},
               {"move_source", d.move_source},
               {"raw_attack", d.raw_attack},
               {"final_impulse_x", d.impulse_x},
               {"final_impulse_z", d.impulse_z},
               {"final_turn", d.final_turn},
               {"final_throttle", d.final_throttle},
               {"final_brake", d.final_brake},
               {"final_strafe", d.final_strafe},
               {"desired_speed", d.desired_speed},
               {"final_eat", d.eat},
               {"final_attack", d.attack},
               {"forage_option", d.forage_option},
               {"leave_patch_option", d.leave_patch_option},
               {"travel_to_memory_option", d.travel_to_memory_option},
               {"avoid_danger_option", d.avoid_danger_option},
               {"explore_option", d.explore_option},
               {"current_option", d.current_option},
               {"option_age_s", d.option_age_s},
               {"option_strength", d.option_strength},
               {"current_patch_id", d.current_patch_id},
               {"best_patch_id", d.best_patch_id},
               {"best_patch_score", d.best_patch_score},
               {"food_payoff_bearing_rel", d.food_payoff_bearing_rel},
               {"food_payoff_strength", d.food_payoff_strength},
               {"nearest_positive_food_dist_norm", d.nearest_positive_food_dist_norm},
               {"positive_food_confidence", d.positive_food_confidence},
               {"reachable_food_bearing_rel", d.reachable_food_bearing_rel},
               {"reachable_food_strength", d.reachable_food_strength},
               {"reachable_food_dist_norm", d.reachable_food_dist_norm},
               {"reachable_food_confidence", d.reachable_food_confidence},
               {"food_payoff_bearing_error", d.food_payoff_bearing_error},
               {"food_payoff_aligned", d.food_payoff_aligned},
               {"food_payoff_anti_aligned", d.food_payoff_anti_aligned},
               {"distant_food_bearing_rel", d.distant_food_bearing_rel},
               {"distant_food_dist_norm", d.distant_food_dist_norm},
               {"distant_food_bearing_error", d.distant_food_bearing_error},
               {"distant_food_aligned", d.distant_food_aligned},
               {"distant_food_anti_aligned", d.distant_food_anti_aligned},
               {"patch_food_gradient_bearing_rel", d.patch_food_gradient_bearing_rel},
               {"patch_food_gradient_strength", d.patch_food_gradient_strength},
               {"patch_food_gradient_improvement", d.patch_food_gradient_improvement},
               {"patch_food_gradient_dist_norm", d.patch_food_gradient_dist_norm},
               {"patch_food_gradient_bearing_error", d.patch_food_gradient_bearing_error},
               {"patch_food_gradient_aligned", d.patch_food_gradient_aligned},
               {"patch_food_gradient_anti_aligned", d.patch_food_gradient_anti_aligned},
               {"water_bearing_rel", d.water_bearing_rel},
               {"water_dist_norm", d.water_dist_norm},
               {"water_confidence", d.water_confidence}};
  // Already sampled by brain_trace_sample_rate; do not sample it again as debug.
  record_event(TelemetryEventType::BRAIN_OUTPUT, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, d.species_id, "debug",
               payload.dump(), true);

  if (impl_ == nullptr) {
    return;
  }
  // Specialized tables are reserved for forensic capture; normal profiles use the
  // bounded asynchronous event queue above so the simulation thread never waits on SQLite.
  if (config_.profile != TelemetryProfile::Forensic &&
      config_.event_mode != TelemetryCaptureMode::Always) {
    return;
  }

  if (!impl_->enqueue([tick = tick_counter_, d, payload = std::move(payload)](Impl& impl) {
    auto *stmt = impl.insert_brain_trace.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
    sqlite3_bind_int64(stmt, 2, d.entity_id);
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(d.genome_id));
    sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(d.species_id));
    BindReal(stmt, 5, d.impulse_x);
    BindReal(stmt, 6, d.impulse_z);
    sqlite3_bind_int(stmt, 7, BoolInt(d.eat));
    sqlite3_bind_int(stmt, 8, d.eat_source);
    sqlite3_bind_int(stmt, 9, BoolInt(d.attack));
    sqlite3_bind_int(stmt, 10, d.move_source);
    sqlite3_bind_int(stmt, 11, 1);
    BindText(stmt, 12, payload.dump());
    impl.insert_brain_trace.step("insert brain trace");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::emit_brain_prediction_sample(
    double sim_time, const BrainPredictionSampleData &d) {
  if (impl_ == nullptr || !config_.enabled || !config_.brain_prediction_samples ||
      config_.event_mode == TelemetryCaptureMode::Off ||
      config_.event_mode == TelemetryCaptureMode::Important) {
    return;
  }

  Json payload{
      {"patch_id", d.patch_id},
      {"energy_frac", d.energy_frac},
      {"hunger", d.hunger},
      {"hidden_state_norm", d.hidden_state_norm},
      {"hidden_state_hash0", d.hidden_state_hash0},
      {"hidden_state_hash1", d.hidden_state_hash1},
      {"pred_food_gain_32", d.pred_food_gain_32},
      {"actual_food_gain_32", d.actual_food_gain_32},
      {"pred_hazard_32", d.pred_hazard_32},
      {"actual_hazard_32", d.actual_hazard_32},
      {"pred_energy_32", d.pred_energy_32},
      {"actual_energy_32", d.actual_energy_32},
      {"pred_patch_value_256", d.pred_patch_value_256},
      {"actual_patch_value_256", d.actual_patch_value_256},
      {"pred_local_plant_density_256", d.pred_local_plant_density_256},
      {"actual_local_plant_density_256", d.actual_local_plant_density_256},
      {"pred_alive_256", d.pred_alive_256},
      {"actual_alive_256", d.actual_alive_256},
      {"abs_error_sum", d.abs_error_sum},
      {"squared_error_sum", d.squared_error_sum},
      {"empowerment_estimate", d.empowerment_estimate},
      {"information_gain_proxy", d.information_gain_proxy},
      {"homeostatic_deviation", d.homeostatic_deviation}};
  // Already sampled by brain_trace_sample_rate; do not sample it again as debug.
  record_event(TelemetryEventType::BRAIN_OUTPUT, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, d.species_id, "debug",
               payload.dump(), true);

  // Specialized tables are reserved for forensic capture; normal profiles use the
  // bounded asynchronous event queue above so the simulation thread never waits on SQLite.
  if (config_.profile != TelemetryProfile::Forensic &&
      config_.event_mode != TelemetryCaptureMode::Always) {
    return;
  }

  if (!impl_->enqueue([tick = tick_counter_, d](Impl& impl) {
    auto *stmt = impl.insert_brain_prediction.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
    sqlite3_bind_int64(stmt, 2, d.entity_id);
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(d.genome_id));
    sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(d.species_id));
    sqlite3_bind_int64(stmt, 5, d.patch_id);
    BindReal(stmt, 6, d.energy_frac);
    BindReal(stmt, 7, d.hunger);
    BindReal(stmt, 8, d.hidden_state_norm);
    BindReal(stmt, 9, d.hidden_state_hash0);
    BindReal(stmt, 10, d.hidden_state_hash1);
    BindReal(stmt, 11, d.pred_food_gain_32);
    BindReal(stmt, 12, d.actual_food_gain_32);
    BindReal(stmt, 13, d.pred_hazard_32);
    BindReal(stmt, 14, d.actual_hazard_32);
    BindReal(stmt, 15, d.pred_energy_32);
    BindReal(stmt, 16, d.actual_energy_32);
    BindReal(stmt, 17, d.pred_patch_value_256);
    BindReal(stmt, 18, d.actual_patch_value_256);
    BindReal(stmt, 19, d.pred_local_plant_density_256);
    BindReal(stmt, 20, d.actual_local_plant_density_256);
    BindReal(stmt, 21, d.pred_alive_256);
    BindReal(stmt, 22, d.actual_alive_256);
    BindReal(stmt, 23, d.abs_error_sum);
    BindReal(stmt, 24, d.squared_error_sum);
    BindReal(stmt, 25, d.empowerment_estimate);
    BindReal(stmt, 26, d.information_gain_proxy);
    BindReal(stmt, 27, d.homeostatic_deviation);
    impl.insert_brain_prediction.step("insert brain prediction sample");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::emit_brain_option_event(double sim_time,
                                              const BrainOptionEventData &d) {
  if (impl_ == nullptr || !config_.enabled ||
      config_.event_mode == TelemetryCaptureMode::Off ||
      config_.event_mode == TelemetryCaptureMode::Important) {
    return;
  }

  Json payload{{"old_option", d.old_option},
               {"new_option", d.new_option},
               {"option_age_s", d.option_age_s},
               {"option_strength", d.option_strength},
               {"option_margin", d.option_margin},
               {"patch_id", d.patch_id},
               {"energy_frac", d.energy_frac},
               {"hunger", d.hunger},
               {"local_grazing", d.local_grazing},
               {"local_danger", d.local_danger},
               {"local_food_density", d.local_food_density},
               {"reason_code", d.reason_code}};
  record_event(TelemetryEventType::BRAIN_OPTION_EVENT, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, d.species_id, "debug",
               payload.dump());

  // Specialized tables are reserved for forensic capture; normal profiles use the
  // bounded asynchronous event queue above so the simulation thread never waits on SQLite.
  if (config_.profile != TelemetryProfile::Forensic &&
      config_.event_mode != TelemetryCaptureMode::Always) {
    return;
  }

  if (!impl_->enqueue([tick = tick_counter_, d](Impl& impl) {
    auto *stmt = impl.insert_brain_option.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
    sqlite3_bind_int64(stmt, 2, d.entity_id);
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(d.genome_id));
    sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(d.species_id));
    sqlite3_bind_int(stmt, 5, d.old_option);
    sqlite3_bind_int(stmt, 6, d.new_option);
    BindReal(stmt, 7, d.option_age_s);
    BindReal(stmt, 8, d.option_strength);
    BindReal(stmt, 9, d.option_margin);
    sqlite3_bind_int64(stmt, 10, d.patch_id);
    BindReal(stmt, 11, d.energy_frac);
    BindReal(stmt, 12, d.hunger);
    BindReal(stmt, 13, d.local_grazing);
    BindReal(stmt, 14, d.local_danger);
    BindReal(stmt, 15, d.local_food_density);
    sqlite3_bind_int(stmt, 16, d.reason_code);
    impl.insert_brain_option.step("insert brain option event");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::emit_patch_memory_event(double sim_time,
                                              const PatchMemoryEventData &d) {
  if (impl_ == nullptr || !config_.enabled ||
      config_.event_mode == TelemetryCaptureMode::Off ||
      config_.event_mode == TelemetryCaptureMode::Important) {
    return;
  }
  if (config_.event_mode == TelemetryCaptureMode::Sampled &&
      !ShouldCaptureSample(config_.debug_event_sample_rate, d.entity_id)) {
    ++events_sampled_out_total_;
    return;
  }

  Json payload{{"event_type", d.event_type},
               {"slot_index", d.slot_index},
               {"patch_id", d.patch_id},
               {"old_expected_food", d.old_expected_food},
               {"new_expected_food", d.new_expected_food},
               {"old_expected_risk", d.old_expected_risk},
               {"new_expected_risk", d.new_expected_risk},
               {"visit_count", d.visit_count},
               {"time_since_last_visit", d.time_since_last_visit},
               {"food_gain_since_entry", d.food_gain_since_entry},
               {"hazard_since_entry", d.hazard_since_entry},
               {"grazing_at_entry", d.grazing_at_entry},
               {"grazing_at_exit", d.grazing_at_exit},
               {"plant_density_at_entry", d.plant_density_at_entry},
               {"plant_density_at_exit", d.plant_density_at_exit}};
  record_event(TelemetryEventType::PATCH_MEMORY_EVENT, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, d.species_id, "debug",
               payload.dump(), true);

  // Specialized tables are reserved for forensic capture; normal profiles use the
  // bounded asynchronous event queue above so the simulation thread never waits on SQLite.
  if (config_.profile != TelemetryProfile::Forensic &&
      config_.event_mode != TelemetryCaptureMode::Always) {
    return;
  }

  if (!impl_->enqueue([tick = tick_counter_, d](Impl& impl) {
    auto *stmt = impl.insert_patch_memory.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
    sqlite3_bind_int64(stmt, 2, d.entity_id);
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(d.genome_id));
    sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(d.species_id));
    sqlite3_bind_int(stmt, 5, d.event_type);
    sqlite3_bind_int(stmt, 6, d.slot_index);
    sqlite3_bind_int64(stmt, 7, d.patch_id);
    BindReal(stmt, 8, d.old_expected_food);
    BindReal(stmt, 9, d.new_expected_food);
    BindReal(stmt, 10, d.old_expected_risk);
    BindReal(stmt, 11, d.new_expected_risk);
    sqlite3_bind_int64(stmt, 12, d.visit_count);
    sqlite3_bind_int64(stmt, 13,
                       static_cast<sqlite3_int64>(d.time_since_last_visit));
    BindReal(stmt, 14, d.food_gain_since_entry);
    BindReal(stmt, 15, d.hazard_since_entry);
    BindReal(stmt, 16, d.grazing_at_entry);
    BindReal(stmt, 17, d.grazing_at_exit);
    BindReal(stmt, 18, d.plant_density_at_entry);
    BindReal(stmt, 19, d.plant_density_at_exit);
    impl.insert_patch_memory.step("insert patch memory event");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::emit_actuation(double sim_time, const ActuationData &d) {
  if (!ShouldCaptureSample(config_.movement_trace_sample_rate, d.entity_id) &&
      config_.profile != TelemetryProfile::Forensic) {
    return;
  }

  Json payload{{"force_x", d.force_x},
               {"force_z", d.force_z},
               {"turn", d.turn},
               {"throttle", d.throttle},
               {"brake", d.brake},
               {"strafe", d.strafe},
               {"desired_speed", d.desired_speed},
               {"speed_fraction", d.speed_fraction},
               {"stuck_time_s", d.stuck_time_s},
               {"water_alignment", d.water_alignment},
               {"movement_model", d.movement_model},
               {"locomotion_mode", d.locomotion_mode},
               {"movement_cost", d.movement_cost},
               {"jumped", d.jumped}};
  record_event(TelemetryEventType::ACTUATION_APPLIED, tick_counter_, sim_time,
               d.entity_id, 0, d.genome_id, 0, "debug", payload.dump());
}

void TelemetrySystem::emit_lineage(double sim_time, genetics::GenomeId child,
                                   genetics::GenomeId parent_a,
                                   genetics::GenomeId parent_b, bool asexual) {
  emit_lineage(sim_time, LineageLinkEventData{.child_genome_id = child,
                                              .parent_a_genome_id = parent_a,
                                              .parent_b_genome_id = parent_b,
                                              .asexual = asexual});
}

void TelemetrySystem::emit_lineage(double sim_time,
                                   const LineageLinkEventData &data) {
  Json payload{{"child_genome_id", data.child_genome_id},
               {"parent_a_genome_id", data.parent_a_genome_id},
               {"parent_b_genome_id", data.parent_b_genome_id},
               {"child", data.child_genome_id},
               {"parent_a", data.parent_a_genome_id},
               {"parent_b", data.parent_b_genome_id},
               {"asexual", data.asexual},
               {"lineage_id", data.lineage_id},
               {"founder_lineage", data.founder_lineage},
               {"generation", data.generation},
               {"birth_patch_id", data.birth_patch_id},
               {"parent_a_patch_id", data.parent_a_patch_id},
               {"parent_b_patch_id", data.parent_b_patch_id},
               {"birth_patch_stage", data.birth_patch_stage},
               {"birth_patch_food_density", data.birth_patch_food_density},
               {"birth_patch_danger", data.birth_patch_danger},
               {"birth_patch_grazing", data.birth_patch_grazing},
               {"offspring_investment_energy", data.offspring_investment_energy}};
  record_event(TelemetryEventType::LINEAGE_LINK, tick_counter_, sim_time, 0, 0,
               data.child_genome_id, 0, "info", payload.dump());
}

void TelemetrySystem::emit_offspring_matured(
    double sim_time, const OffspringMaturedEventData &data) {
  Json payload{{"entity_id", data.entity_id},
               {"genome_id", data.genome_id},
               {"lineage_id", data.lineage_id},
               {"founder_lineage", data.founder_lineage},
               {"generation", data.generation},
               {"birth_patch_id", data.birth_patch_id},
               {"birth_patch_stage", data.birth_patch_stage},
               {"birth_patch_food_density", data.birth_patch_food_density},
               {"birth_patch_grazing", data.birth_patch_grazing},
               {"birth_patch_danger", data.birth_patch_danger},
               {"offspring_investment_energy", data.offspring_investment_energy},
               {"age_at_maturity", data.age_at_maturity},
               {"energy_at_maturity", data.energy_at_maturity}};
  record_event(TelemetryEventType::OFFSPRING_MATURED, tick_counter_, sim_time,
               data.entity_id, 0, data.genome_id, 0, "info", payload.dump());
}

void TelemetrySystem::emit_offspring_cold_start(
    double sim_time, const OffspringColdStartEventData &data) {
  Json payload{{"entity_id", data.entity_id},
               {"genome_id", data.genome_id},
               {"lineage_id", data.lineage_id},
               {"founder_lineage", data.founder_lineage},
               {"generation", data.generation},
               {"birth_patch_id", data.birth_patch_id},
               {"birth_patch_stage", data.birth_patch_stage},
               {"birth_patch_food_density", data.birth_patch_food_density},
               {"birth_patch_grazing", data.birth_patch_grazing},
               {"birth_patch_danger", data.birth_patch_danger},
               {"offspring_investment_energy", data.offspring_investment_energy},
               {"spawn_energy_fraction", data.spawn_energy_fraction},
               {"spawn_hunger", data.spawn_hunger},
               {"child_max_energy", data.child_max_energy},
               {"child_start_energy_fraction", data.child_start_energy_fraction},
               {"parent_energy_before", data.parent_energy_before},
               {"parent_energy_after", data.parent_energy_after},
               {"parent_successful_feeds", data.parent_successful_feeds},
               {"effective_reproduction_threshold", data.effective_reproduction_threshold},
               {"nearest_reachable_plant_distance", data.nearest_reachable_plant_distance},
               {"parent_lifetime_feed_count", data.parent_lifetime_feed_count},
               {"parent_brain_attributed_feed_fraction", data.parent_brain_attributed_feed_fraction}};
  record_event(TelemetryEventType::OFFSPRING_COLD_START, tick_counter_, sim_time,
               data.entity_id, 0, data.genome_id, data.species_id, "info",
               payload.dump());
}

void TelemetrySystem::emit_offspring_first_feed(
    double sim_time, const OffspringFirstFeedEventData &data) {
  Json payload{{"entity_id", data.entity_id},
               {"genome_id", data.genome_id},
               {"lineage_id", data.lineage_id},
               {"founder_lineage", data.founder_lineage},
               {"generation", data.generation},
               {"birth_patch_id", data.birth_patch_id},
               {"ticks_to_first_feed", data.ticks_to_first_feed},
               {"eat_source", data.eat_source},
               {"energy_transferred", data.energy_transferred},
               {"death_before_feed", data.death_before_feed},
               {"death_cause", to_string(data.death_cause)}};
  record_event(TelemetryEventType::OFFSPRING_FIRST_FEED, tick_counter_, sim_time,
               data.entity_id, 0, data.genome_id, data.species_id, "info",
               payload.dump());
}

void TelemetrySystem::emit_traits(double sim_time, genetics::GenomeId genome_id,
                                  const std::vector<float> &traits) {
  Json payload;
  payload["traits"] = traits;
  record_event(TelemetryEventType::GENOME_TRAITS, tick_counter_, sim_time, 0, 0,
               genome_id, 0, "debug", payload.dump());
}

void TelemetrySystem::record_memory_grid(
    std::uint64_t tick, double sim_time,
    const EcologicalMemoryTelemetry &telemetry,
    const EcologicalMemoryConfig &memory_config) {
  if (!config_.enabled || impl_ == nullptr) {
    return;
  }

  const std::uint64_t total_cells =
      static_cast<std::uint64_t>(
          std::max<std::uint32_t>(1, memory_config.width_cells)) *
      static_cast<std::uint64_t>(
          std::max<std::uint32_t>(1, memory_config.height_cells));

  if (!impl_->enqueue([tick, sim_time, telemetry, total_cells](Impl& impl) {
    for (std::size_t i = 0; i < kEcologicalMemoryTraceCount; ++i) {
      const auto trace = static_cast<EcologicalMemoryTrace>(i);
      const auto &summary = telemetry.traces[i];
      const double active_fraction =
          total_cells > 0 ? static_cast<double>(summary.active_cells) /
                                static_cast<double>(total_cells)
                          : 0.0;
      const double p95_over_mean =
          summary.mean > 1e-9 ? summary.p95 / summary.mean : 0.0;

      auto *stmt = impl.insert_memory_grid.get();
      sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
      BindReal(stmt, 2, sim_time);
      BindText(stmt, 3, to_string(trace));
      BindReal(stmt, 4, summary.mean);
      BindReal(stmt, 5, summary.max);
      BindReal(stmt, 6, summary.p95);
      BindReal(stmt, 7, summary.deposited);
      sqlite3_bind_int64(stmt, 8,
                         static_cast<sqlite3_int64>(summary.active_cells));
      sqlite3_bind_int64(stmt, 9, static_cast<sqlite3_int64>(total_cells));
      BindReal(stmt, 10, active_fraction);
      BindReal(stmt, 11, p95_over_mean);
      BindReal(stmt, 12, summary.hotspot.x);
      BindReal(stmt, 13, summary.hotspot.z);
      BindReal(stmt, 14, telemetry.update_ms);
      sqlite3_bind_int64(
          stmt, 15, static_cast<sqlite3_int64>(telemetry.perception_samples));
      sqlite3_bind_int64(stmt, 16,
                         static_cast<sqlite3_int64>(telemetry.plant_samples));
      impl.insert_memory_grid.step("insert memory grid summary");
      ++impl.buffered_writes;
    }
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::emit_patch_event(double sim_time, const PatchImpact &impact) {
  if (!config_.enabled || impl_ == nullptr || config_.event_mode == TelemetryCaptureMode::Off) {
    return;
  }
  Json payload{{"patch_id", impact.patch_id},
               {"event_type", to_string(impact.kind)},
               {"source_entity_id", impact.source_entity_id},
               {"source_stable_id", impact.source_stable_id},
               {"target_entity_id", impact.target_entity_id},
               {"target_stable_id", impact.target_stable_id},
               {"lineage_id", impact.lineage_id},
               {"founder_lineage", impact.founder_lineage},
               {"generation", impact.generation},
               {"plant_species_id", impact.plant_species_id},
               {"resource_guild", impact.resource_guild},
               {"amount", static_cast<double>(impact.amount_milli) / 1000.0},
               {"energy_delta", static_cast<double>(impact.energy_milli) / 1000.0},
               {"damage_delta", static_cast<double>(impact.damage_milli) / 1000.0},
               {"pre_stage", to_string(impact.pre_stage)},
               {"post_stage", to_string(impact.post_stage)},
               {"pre_total_biomass", impact.pre_total_biomass},
               {"post_total_biomass", impact.post_total_biomass},
               {"pre_grazing", impact.pre_grazing},
               {"post_grazing", impact.post_grazing},
               {"pre_corpse", impact.pre_corpse},
               {"post_corpse", impact.post_corpse}};
  record_event(TelemetryEventType::PATCH_EVENT,
               impact.tick,
               sim_time,
               0,
               0,
               0,
               0,
               "debug",
               payload.dump());
  if (!impl_->enqueue([sim_time, impact](Impl& impl) {
    auto *stmt = impl.insert_patch_event.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(impact.tick));
    BindReal(stmt, 2, sim_time);
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(impact.patch_id));
    BindText(stmt, 4, to_string(impact.kind));
    sqlite3_bind_int64(stmt, 5, static_cast<sqlite3_int64>(impact.source_entity_id));
    sqlite3_bind_int64(stmt, 6, static_cast<sqlite3_int64>(impact.source_stable_id));
    sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(impact.target_entity_id));
    sqlite3_bind_int64(stmt, 8, static_cast<sqlite3_int64>(impact.target_stable_id));
    sqlite3_bind_int64(stmt, 9, static_cast<sqlite3_int64>(impact.lineage_id));
    sqlite3_bind_int64(stmt, 10, static_cast<sqlite3_int64>(impact.founder_lineage));
    sqlite3_bind_int64(stmt, 11, static_cast<sqlite3_int64>(impact.generation));
    sqlite3_bind_int64(stmt, 12, static_cast<sqlite3_int64>(impact.plant_species_id));
    sqlite3_bind_int64(stmt, 13, static_cast<sqlite3_int64>(impact.resource_guild));
    BindReal(stmt, 14, static_cast<double>(impact.amount_milli) / 1000.0);
    BindReal(stmt, 15, static_cast<double>(impact.energy_milli) / 1000.0);
    BindReal(stmt, 16, static_cast<double>(impact.damage_milli) / 1000.0);
    BindText(stmt, 17, to_string(impact.pre_stage));
    BindText(stmt, 18, to_string(impact.post_stage));
    BindReal(stmt, 19, impact.pre_total_biomass);
    BindReal(stmt, 20, impact.post_total_biomass);
    BindReal(stmt, 21, impact.pre_grazing);
    BindReal(stmt, 22, impact.post_grazing);
    BindReal(stmt, 23, impact.pre_corpse);
    BindReal(stmt, 24, impact.post_corpse);
    impl.insert_patch_event.step("insert patch event");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::record_patch_snapshot(const PatchTelemetrySnapshot &snapshot) {
  if (!config_.enabled || impl_ == nullptr) {
    return;
  }
  if (!impl_->enqueue([snapshot, run_id = config_.run_id](Impl& impl) {
    Json biomass = Json::array();
    Json seed_bank = Json::array();
    for (std::size_t i = 0; i < snapshot.biomass.size(); ++i) {
      biomass.push_back(snapshot.biomass[i]);
      seed_bank.push_back(snapshot.seed_bank[i]);
    }
    auto *stmt = impl.insert_patch_snapshot.get();
    BindText(stmt, 1, run_id);
    sqlite3_bind_int64(stmt, 2, static_cast<sqlite3_int64>(snapshot.tick));
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(snapshot.window_id));
    BindReal(stmt, 4, snapshot.sim_time);
    sqlite3_bind_int64(stmt, 5, static_cast<sqlite3_int64>(snapshot.patch_id));
    sqlite3_bind_int64(stmt, 6, static_cast<sqlite3_int64>(snapshot.ix));
    sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(snapshot.iz));
    sqlite3_bind_int64(stmt, 8, static_cast<sqlite3_int64>(snapshot.biome_id));
    sqlite3_bind_int64(stmt, 9, static_cast<sqlite3_int64>(snapshot.water_zone));
    BindText(stmt, 10, to_string(snapshot.stage));
    BindReal(stmt, 11, snapshot.nutrient_fast);
    BindReal(stmt, 12, snapshot.nutrient_slow);
    BindReal(stmt, 13, snapshot.moisture);
    BindReal(stmt, 14, snapshot.grazing_short);
    BindReal(stmt, 15, snapshot.grazing_long);
    BindReal(stmt, 16, snapshot.traffic);
    BindReal(stmt, 17, snapshot.danger);
    BindReal(stmt, 18, snapshot.corpse_nutrients);
    BindReal(stmt, 19, snapshot.disturbance);
    BindReal(stmt, 20, snapshot.total_biomass);
    for (std::size_t i = 0; i < snapshot.biomass.size(); ++i) {
      BindReal(stmt, static_cast<int>(21 + i), snapshot.biomass[i]);
    }
    for (std::size_t i = 0; i < snapshot.seed_bank.size(); ++i) {
      BindReal(stmt, static_cast<int>(29 + i), snapshot.seed_bank[i]);
    }
    BindText(stmt, 37, biomass.dump());
    BindText(stmt, 38, seed_bank.dump());
    sqlite3_bind_int64(stmt, 39, static_cast<sqlite3_int64>(snapshot.plant_count));
    BindReal(stmt, 40, snapshot.creature_density);
    BindReal(stmt, 41, snapshot.recent_visits);
    BindReal(stmt, 42, snapshot.recent_food_gain);
    BindReal(stmt, 43, snapshot.recent_births);
    BindReal(stmt, 44, snapshot.recent_deaths);
    BindReal(stmt, 45, snapshot.carrying_capacity);
    sqlite3_bind_int64(stmt, 46, static_cast<sqlite3_int64>(snapshot.version));
    impl.insert_patch_snapshot.step("insert patch snapshot");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::force_snapshot(std::string reason) {
  if (config_.anomaly_snapshots && forced_snapshot_reason_.empty()) {
    forced_snapshot_reason_ = std::move(reason);
  }
}

void TelemetrySystem::flush() {
  if (!config_.enabled || impl_ == nullptr) {
    return;
  }
  try {
    impl_->drain_queue();
    if (const std::string writer_error = impl_->consume_writer_error();
        !writer_error.empty()) {
      throw std::runtime_error(writer_error);
    }
    std::lock_guard db_lock(impl_->db_mutex);
    impl_->commit_and_restart();
  } catch (const std::exception &e) {
    HandleError("flush", e.what());
  }
}

void TelemetrySystem::RecordTick(SimulationContext &context) {
  if (config_.tick_metrics_mode == TelemetryCaptureMode::Off) {
    return;
  }

  auto &registry = context.registry();
  const EnergyStats energy = ComputeEnergyStats(registry);
  const std::size_t plants = CountAlivePlants(registry);
  const std::size_t creatures = energy.count;
  std::uint64_t births_total = 0;
  std::uint64_t deaths_total = 0;
  if (const auto *counters = context.world().population_event_counters()) {
    births_total = counters->births_total;
    deaths_total = counters->deaths_total;
  }
  const std::uint64_t births_delta = births_total - prev_births_total_;
  const std::uint64_t deaths_delta = deaths_total - prev_deaths_total_;
  prev_births_total_ = births_total;
  prev_deaths_total_ = deaths_total;

  double soil_mean = 0.0;
  if (const auto *volume = context.world().soil_volume()) {
    soil_mean = volume->mean_nitrogen();
  }

  if (!impl_->enqueue([tick = context.tick_count(), sim_time = context.simulation_time(),
                       fixed_dt = context.fixed_dt(), wall_ms = TotalFrameMs(context.telemetry()),
                       registry_size = registry.storage<entt::entity>().in_use(),
                       forced_snapshot = forced_snapshot_reason_.empty() ? 0 : 1,
                       creatures, plants, births_delta, deaths_delta, births_total,
                       deaths_total, energy, soil_mean](Impl& impl) {
    auto *stmt = impl.insert_tick.get();
    sqlite3_bind_int64(stmt, 1,
                       static_cast<sqlite3_int64>(tick));
    BindReal(stmt, 2, sim_time);
    BindReal(stmt, 3, fixed_dt);
    BindReal(stmt, 4, wall_ms);
    sqlite3_bind_int64(
        stmt, 5,
        static_cast<sqlite3_int64>(registry_size));
    sqlite3_bind_int64(stmt, 6, static_cast<sqlite3_int64>(creatures));
    sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(plants));
    sqlite3_bind_int64(stmt, 8, static_cast<sqlite3_int64>(births_delta));
    sqlite3_bind_int64(stmt, 9, static_cast<sqlite3_int64>(deaths_delta));
    sqlite3_bind_int64(stmt, 10, static_cast<sqlite3_int64>(births_total));
    sqlite3_bind_int64(stmt, 11, static_cast<sqlite3_int64>(deaths_total));
    BindReal(stmt, 12, energy.mean);
    BindReal(stmt, 13, energy.min);
    BindReal(stmt, 14, energy.max);
    BindReal(stmt, 15, energy.stddev);
    BindReal(stmt, 16, soil_mean);
    sqlite3_bind_int(stmt, 17, forced_snapshot);
    impl.insert_tick.step("insert tick");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }

  if (context.tick_count() %
          std::max<std::uint64_t>(1, config_.entity_snapshot_interval_ticks) ==
      0) {
    double hydration_sum = 0.0;
    double hydration_p10 = 1.0;
    std::uint64_t hydration_count = 0;
    std::uint64_t thirsty_count = 0;
    std::uint64_t dehydrated_count = 0;
    auto hydration_view = registry.view<HydrationComponent>();
    std::vector<double> hydration_values;
    for (auto entity : hydration_view) {
      const auto &hydration = hydration_view.get<HydrationComponent>(entity);
      const double fraction = std::clamp(
          hydration.water / std::max(1.0, hydration.max_water), 0.0, 1.0);
      hydration_sum += fraction;
      hydration_values.push_back(fraction);
      ++hydration_count;
      if (fraction < 0.50)
        ++thirsty_count;
      if (hydration.dehydrated)
        ++dehydrated_count;
    }
    if (!hydration_values.empty()) {
      std::sort(hydration_values.begin(), hydration_values.end());
      hydration_p10 =
          hydration_values[static_cast<std::size_t>(std::min<std::uint64_t>(
              hydration_values.size() - 1,
              static_cast<std::uint64_t>(hydration_values.size() / 10)))];
    }

    double plant_water_sum = 0.0;
    double plant_stress_sum = 0.0;
    std::uint64_t plant_water_count = 0;
    std::uint64_t drought_count = 0;
    auto plant_water_view = registry.view<PlantWaterComponent>();
    for (auto entity : plant_water_view) {
      const auto &water = plant_water_view.get<PlantWaterComponent>(entity);
      plant_water_sum += water.availability;
      plant_stress_sum += water.stress;
      ++plant_water_count;
      if (water.drought_time > 0.0)
        ++drought_count;
    }

    const auto* environment_stats = context.world().environment_stats();
    if (hydration_count > 0 || plant_water_count > 0 || environment_stats != nullptr) {
      Json payload{
          {"mean_hydration",
           hydration_count > 0
               ? hydration_sum / static_cast<double>(hydration_count)
               : 1.0},
          {"p10_hydration", hydration_p10},
          {"thirsty_count", thirsty_count},
          {"dehydrated_count", dehydrated_count},
          {"mean_plant_water_availability",
           plant_water_count > 0
               ? plant_water_sum / static_cast<double>(plant_water_count)
               : 1.0},
          {"mean_plant_water_stress",
           plant_water_count > 0
               ? plant_stress_sum / static_cast<double>(plant_water_count)
               : 0.0},
          {"drought_stressed_plants", drought_count},
      };
      if (environment_stats != nullptr) {
        const auto& d = environment_stats->demography;  // Cumulative since tick 0.
        payload["plant_demography"] = {
            {"seed_attempts", d.seed_attempts},
            {"rejected_crowded", d.rejected_crowded},
            {"rejected_terrain", d.rejected_terrain},
            {"rejected_capacity", d.rejected_capacity},
            {"rejected_establishment", d.rejected_establishment},
            {"rejected_soil", d.rejected_soil},
            {"wind_established", d.wind_established},
            {"gut_seeds_carried", d.gut_seeds_carried},
            {"gut_established", d.gut_established},
            {"gut_failed", d.gut_failed},
            {"deaths_drought", d.deaths_drought},
            {"deaths_other", d.deaths_other},
        };
      }
      record_event(TelemetryEventType::TICK_SNAPSHOT, context.tick_count(),
                   context.simulation_time(), 0, 0, 0, 0, "info",
                   payload.dump());
    }
  }

  if (config_.profile == TelemetryProfile::Lean || !config_.plant_patch_summaries) {
    return;
  }

  struct PatchSummary {
    std::uint64_t live{0};
    std::uint64_t dormant{0};
    double total_energy{0.0};
    double max_energy{0.0};
  };
  std::map<std::uint32_t, PatchSummary> patches;
  auto plant_view = registry.view<PlantComponent>();
  for (auto entity : plant_view) {
    const auto &plant = plant_view.get<PlantComponent>(entity);
    if (plant.patch_id == PlantComponent::kNoPatch) {
      continue;
    }
    auto &summary = patches[plant.patch_id];
    if (plant.alive) {
      ++summary.live;
    } else {
      ++summary.dormant;
    }
    summary.total_energy += plant.energy;
    summary.max_energy = std::max(summary.max_energy, plant.energy);
  }
  if (!patches.empty() && !impl_->enqueue([tick = context.tick_count(),
      sim_time = context.simulation_time(), patches = std::move(patches)](Impl& impl) {
    for (const auto &[patch_id, summary] : patches) {
      const std::uint64_t plant_total = summary.live + summary.dormant;
      auto *stmt = impl.insert_plant_patch.get();
      sqlite3_bind_int64(stmt, 1,
                         static_cast<sqlite3_int64>(tick));
      BindReal(stmt, 2, sim_time);
      sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(patch_id));
      sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(summary.live));
      sqlite3_bind_int64(stmt, 5, static_cast<sqlite3_int64>(summary.dormant));
      BindReal(stmt, 6, summary.total_energy);
      BindReal(stmt, 7,
               plant_total > 0
                   ? summary.total_energy / static_cast<double>(plant_total)
                   : 0.0);
      BindReal(stmt, 8, summary.max_energy);
      impl.insert_plant_patch.step("insert plant patch summary");
      ++impl.buffered_writes;
    }
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::RecordDiseaseSummary(SimulationContext &context) {
  if (config_.tick_metrics_mode == TelemetryCaptureMode::Off) {
    return;
  }
  auto& registry = context.registry();
  const auto* config = registry.ctx().find<DiseaseConfig>();
  const auto* state = registry.ctx().find<DiseaseState>();
  if (config == nullptr || !config->enabled || state == nullptr ||
      state->last_update_tick != context.tick_count()) {
    return;
  }

  struct Summary {
    std::uint64_t tick{0};
    double sim_time{0.0};
    std::uint64_t population{0}, infected{0}, immune_hosts{0}, distinct_antigens{0};
    std::uint64_t infections{0}, recoveries{0}, deaths{0};
    DiseaseState totals{};
    double mean_virulence{0.0}, virulence_m2{0.0};
    double investment_sum{0.0}, receptor_diversity{0.0};
    // Fixed high-byte partitions provide a stable, explicit clustering across runs.
    std::array<std::uint64_t, 256> receptor_clusters{}, antigen_clusters{};
    std::array<std::uint64_t, 32> receptor_one_bits{}, antigen_one_bits{};
  } data;
  data.tick = context.tick_count();
  data.sim_time = context.simulation_time();
  data.totals = *state;
  data.infections = state->total_infections - prev_disease_infections_;
  data.recoveries = state->total_recoveries - prev_disease_recoveries_;
  data.deaths = state->total_deaths - prev_disease_deaths_;
  prev_disease_infections_ = state->total_infections;
  prev_disease_recoveries_ = state->total_recoveries;
  prev_disease_deaths_ = state->total_deaths;
  disease_antigens_.clear();
  auto creatures = registry.view<MetabolismComponent>();
  for (const auto entity : creatures) {
    if (creatures.get<MetabolismComponent>(entity).energy <= 0.0) {
      continue;
    }
    ++data.population;
    if (const auto* immunity = registry.try_get<ImmunityComponent>(entity)) {
      ++data.immune_hosts;
      data.investment_sum += immunity->investment;
      for (const auto receptor : immunity->receptors) {
        ++data.receptor_clusters[receptor >> 24U];
        for (unsigned bit = 0; bit < 32; ++bit) {
          data.receptor_one_bits[bit] += (receptor >> bit) & 1U;
        }
      }
    }
    if (const auto* infection = registry.try_get<InfectionComponent>(entity)) {
      ++data.infected;
      const double delta = infection->strain.virulence - data.mean_virulence;
      data.mean_virulence += delta / static_cast<double>(data.infected);
      data.virulence_m2 += delta * (infection->strain.virulence - data.mean_virulence);
      const auto antigen = infection->strain.antigen;
      disease_antigens_.push_back(antigen);
      ++data.antigen_clusters[antigen >> 24U];
      for (unsigned bit = 0; bit < 32; ++bit) {
        data.antigen_one_bits[bit] += (antigen >> bit) & 1U;
      }
    }
  }
  std::sort(disease_antigens_.begin(), disease_antigens_.end());
  data.distinct_antigens = static_cast<std::uint64_t>(
      std::unique(disease_antigens_.begin(), disease_antigens_.end()) - disease_antigens_.begin());
  if (data.immune_hosts > 0) {
    for (const auto count : data.receptor_clusters) {
      if (count == 0) continue;
      const double frequency = static_cast<double>(count) / (2.0 * data.immune_hosts);
      data.receptor_diversity -= frequency * std::log(frequency);
    }
  }
  // Only copied observation data crosses the writer boundary, never ECS pointers.
  if (!impl_->enqueue([data, emit_event = config_.event_mode != TelemetryCaptureMode::Off](Impl& impl) {
    Json receptor_clusters = Json::array(), antigen_clusters = Json::array();
    for (std::size_t cluster = 0; cluster < data.receptor_clusters.size(); ++cluster) {
      if (data.receptor_clusters[cluster] > 0) {
        receptor_clusters.push_back({cluster, data.receptor_clusters[cluster]});
      }
      if (data.antigen_clusters[cluster] > 0) {
        antigen_clusters.push_back({cluster, data.antigen_clusters[cluster]});
      }
    }
    const Json payload{
        {"cluster_definition", "most_significant_8_bits"},
        {"receptor_clusters", std::move(receptor_clusters)},
        {"antigen_clusters", std::move(antigen_clusters)},
        {"receptor_one_bits", data.receptor_one_bits},
        {"antigen_one_bits", data.antigen_one_bits},
        {"receptor_count", 2 * data.immune_hosts},
    };
    auto* stmt = impl.insert_disease_summary.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(data.tick));
    BindReal(stmt, 2, data.sim_time);
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(data.population));
    sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(data.infected));
    BindReal(stmt, 5, data.population > 0 ? static_cast<double>(data.infected) / data.population : 0.0);
    sqlite3_bind_int64(stmt, 6, static_cast<sqlite3_int64>(data.infections));
    sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(data.recoveries));
    sqlite3_bind_int64(stmt, 8, static_cast<sqlite3_int64>(data.deaths));
    sqlite3_bind_int64(stmt, 9, static_cast<sqlite3_int64>(data.totals.total_infections));
    sqlite3_bind_int64(stmt, 10, static_cast<sqlite3_int64>(data.totals.total_recoveries));
    sqlite3_bind_int64(stmt, 11, static_cast<sqlite3_int64>(data.totals.total_deaths));
    sqlite3_bind_int64(stmt, 12, static_cast<sqlite3_int64>(data.distinct_antigens));
    BindReal(stmt, 13, data.mean_virulence);
    BindReal(stmt, 14, data.infected > 0 ? std::sqrt(data.virulence_m2 / data.infected) : 0.0);
    BindReal(stmt, 15, data.receptor_diversity);
    BindReal(stmt, 16, data.immune_hosts > 0 ? data.investment_sum / data.immune_hosts : 0.0);
    BindText(stmt, 17, payload.dump());
    impl.insert_disease_summary.step("insert disease summary");
    ++impl.buffered_writes;
    if (emit_event) {
      Json disease = payload;
      disease["prevalence"] = data.population > 0 ? static_cast<double>(data.infected) / data.population : 0.0;
      disease["infected"] = data.infected;
      disease["new_infections"] = data.infections;
      disease["recoveries"] = data.recoveries;
      disease["deaths"] = data.deaths;
      disease["infections_total"] = data.totals.total_infections;
      disease["recoveries_total"] = data.totals.total_recoveries;
      disease["deaths_total"] = data.totals.total_deaths;
      disease["distinct_antigens"] = data.distinct_antigens;
      disease["mean_virulence"] = data.mean_virulence;
      disease["sd_virulence"] = data.infected > 0 ? std::sqrt(data.virulence_m2 / data.infected) : 0.0;
      disease["host_receptor_diversity"] = data.receptor_diversity;
      disease["mean_investment"] = data.immune_hosts > 0 ? data.investment_sum / data.immune_hosts : 0.0;
      impl.write_event(data.tick, data.sim_time, "tick_snapshot", 0, 0, 0, 0,
                       "info", Json{{"disease", std::move(disease)}}.dump());
    }
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::RecordEnergyAccounting(SimulationContext &context) {
  const EnergyAccountingFrame *frame = context.world().energy_economy().frame();
  if (frame == nullptr || !frame->finalized || frame->tick != context.tick_count()) {
    return;
  }

  if (!impl_->enqueue([data = *frame](Impl& impl) {
    const auto* frame = &data;
    const auto effect = [&](EnergyFlowKind kind) {
      return frame->tracked_storage_effects[static_cast<std::size_t>(kind)];
    };
    auto *stmt = impl.insert_energy_accounting.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(frame->tick));
    BindText(stmt, 2, "v2_active");  // schema column; V2 is the only energy model
    BindReal(stmt, 3, frame->opening.creature_metabolic);
    BindReal(stmt, 4, frame->opening.creature_gut_substrate);
    BindReal(stmt, 5, frame->opening.plant_stored);
    BindReal(stmt, 6, frame->closing.creature_metabolic);
    BindReal(stmt, 7, frame->closing.creature_gut_substrate);
    BindReal(stmt, 8, frame->closing.plant_stored);
    sqlite3_bind_int64(stmt, 9, static_cast<sqlite3_int64>(frame->opening.creature_count));
    sqlite3_bind_int64(stmt, 10, static_cast<sqlite3_int64>(frame->opening.plant_count));
    sqlite3_bind_int64(stmt, 11, static_cast<sqlite3_int64>(frame->closing.creature_count));
    sqlite3_bind_int64(stmt, 12, static_cast<sqlite3_int64>(frame->closing.plant_count));
    BindReal(stmt, 13, frame->opening_discontinuity);
    BindReal(stmt, 14, frame->observed_storage_delta);
    BindReal(stmt, 15, frame->tracked_storage_delta);
    BindReal(stmt, 16, frame->closure_error);
    BindReal(stmt, 17, effect(EnergyFlowKind::ExternalInput));
    BindReal(stmt, 18, effect(EnergyFlowKind::MetabolicDissipation));
    BindReal(stmt, 19, effect(EnergyFlowKind::LocomotionDissipation));
    BindReal(stmt, 20, effect(EnergyFlowKind::HydrationDissipation));
    BindReal(stmt, 21, effect(EnergyFlowKind::HerbivoryConversion));
    BindReal(stmt, 22, effect(EnergyFlowKind::DigestionDissipation));
    BindReal(stmt, 23, effect(EnergyFlowKind::PredationConversion));
    BindReal(stmt, 24, effect(EnergyFlowKind::ReproductionConversion));
    BindReal(stmt, 25, effect(EnergyFlowKind::LifecycleAdjustment));
    BindReal(stmt, 26, effect(EnergyFlowKind::PlantSeedingAdjustment));
    BindReal(stmt, 27, effect(EnergyFlowKind::DeathExport));
    BindReal(stmt, 28, effect(EnergyFlowKind::PlantCleanupExport));
    BindReal(stmt, 29, effect(EnergyFlowKind::PopulationControlAdjustment));
    BindReal(stmt, 30, effect(EnergyFlowKind::GodToolAdjustment));
    BindReal(stmt, 31, frame->primary_production);
    BindReal(stmt, 32, frame->consumer_demand);
    BindReal(stmt, 33, frame->assimilated_energy);
    BindReal(stmt, 34, frame->metabolic_movement_expenditure);
    BindReal(stmt, 35, frame->reproductive_investment);
    BindReal(stmt, 36, frame->nutrient_uptake);
    BindReal(stmt, 37, frame->nutrient_return);
    BindReal(stmt,
             38,
             frame->primary_production > 0.0
                 ? frame->consumer_demand / frame->primary_production
                 : 0.0);
    BindReal(stmt,
             39,
             frame->metabolic_movement_expenditure > 0.0
                 ? frame->assimilated_energy /
                       frame->metabolic_movement_expenditure
                 : 0.0);
    BindReal(stmt,
             40,
             frame->cumulative_assimilated_energy > 0.0
                 ? frame->cumulative_reproductive_investment /
                       frame->cumulative_assimilated_energy
                 : 0.0);
    BindReal(stmt, 41, frame->edible_biomass_local_demand_ratio);
    BindReal(stmt,
             42,
             frame->nutrient_return > 0.0
                 ? frame->nutrient_uptake / frame->nutrient_return
                 : 0.0);
    BindReal(stmt, 43, frame->resource_recovery_ticks);
    sqlite3_bind_int(stmt, 44, frame->resource_recovery_active ? 1 : 0);
    BindReal(stmt, 45, frame->opening_nitrogen.soil_mineral);
    BindReal(stmt, 46, frame->opening_nitrogen.plant_stored);
    BindReal(stmt, 47, frame->opening_nitrogen.creature_gut);
    BindReal(stmt, 48, frame->closing_nitrogen.soil_mineral);
    BindReal(stmt, 49, frame->closing_nitrogen.plant_stored);
    BindReal(stmt, 50, frame->closing_nitrogen.creature_gut);
    BindReal(stmt, 51, frame->nitrogen_opening_discontinuity);
    BindReal(stmt, 52, frame->external_nitrogen_input);
    BindReal(stmt, 53, frame->nitrogen_export);
    BindReal(stmt, 54, frame->observed_nitrogen_delta);
    BindReal(stmt, 55, frame->nitrogen_closure_error);
    BindReal(stmt, 56, effect(EnergyFlowKind::DiseaseDissipation));
    impl.insert_energy_accounting.step("insert energy accounting");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::RecordSystemTimings(SimulationContext &context) {
  if (config_.system_timing_mode == TelemetryCaptureMode::Off) {
    return;
  }

  // The writer owns a completed copy, never a live SimulationContext reference.
  if (!impl_->enqueue([tick = context.tick_count(), telemetry = context.telemetry()](Impl& impl) {
    for (const auto &timing : telemetry.system_timings) {
      auto *stmt = impl.insert_system_timing.get();
      sqlite3_bind_int64(stmt, 1,
                         static_cast<sqlite3_int64>(tick));
      sqlite3_bind_int(stmt, 2, static_cast<int>(timing.phase));
      BindText(stmt, 3, timing.system_name);
      BindReal(stmt, 4, timing.duration_ms);
      impl.insert_system_timing.step("insert system timing");
      ++impl.buffered_writes;

      if (timing.has_job_delta && (timing.job_delta.parallel_for_jobs > 0 ||
                                   timing.job_delta.parallel_for_items > 0)) {
        auto *job_stmt = impl.insert_system_job_metric.get();
        sqlite3_bind_int64(job_stmt, 1,
                           static_cast<sqlite3_int64>(tick));
        sqlite3_bind_int(job_stmt, 2, static_cast<int>(timing.phase));
        BindText(job_stmt, 3, timing.system_name);
        sqlite3_bind_int64(
            job_stmt, 4,
            static_cast<sqlite3_int64>(timing.job_delta.worker_count));
        sqlite3_bind_int64(
            job_stmt, 5,
            static_cast<sqlite3_int64>(timing.job_delta.parallel_for_jobs));
        sqlite3_bind_int64(
            job_stmt, 6,
            static_cast<sqlite3_int64>(timing.job_delta.parallel_for_chunks));
        sqlite3_bind_int64(
            job_stmt, 7,
            static_cast<sqlite3_int64>(timing.job_delta.parallel_for_items));
        BindReal(job_stmt, 8,
                 static_cast<double>(timing.job_delta.main_thread_wait_ns) /
                     1'000'000.0);
        BindReal(job_stmt, 9,
                 static_cast<double>(timing.job_delta.worker_busy_ns) /
                     1'000'000.0);
        sqlite3_bind_int64(
            job_stmt, 10,
            static_cast<sqlite3_int64>(timing.job_delta.queue_depth_max));
        impl.insert_system_job_metric.step("insert system job metric");
        ++impl.buffered_writes;
      }
    }
    for (const auto& kernel : telemetry.kernel_timings) {
      auto* stmt = impl.insert_kernel_metric.get();
      sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
      BindText(stmt, 2, kernel.kernel_name);
      sqlite3_bind_int64(stmt, 3, kernel.worker_count);
      sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(kernel.chunks));
      sqlite3_bind_int64(stmt, 5, static_cast<sqlite3_int64>(kernel.items));
      BindReal(stmt, 6, kernel.wall_ms);
      BindReal(stmt, 7, kernel.worker_busy_ms);
      BindReal(stmt, 8, kernel.caller_busy_ms);
      BindReal(stmt, 9, kernel.min_chunk_ms);
      BindReal(stmt, 10, kernel.max_chunk_ms);
      BindReal(stmt, 11, kernel.total_chunk_ms);
      impl.insert_kernel_metric.step("insert kernel metric");
      ++impl.buffered_writes;
    }
    for (const auto &timing : telemetry.subphase_timings) {
      auto *stmt = impl.insert_system_timing.get();
      sqlite3_bind_int64(stmt, 1,
                         static_cast<sqlite3_int64>(tick));
      sqlite3_bind_int(stmt, 2, static_cast<int>(timing.phase));
      BindText(stmt, 3, timing.system_name);
      BindReal(stmt, 4, timing.duration_ms);
      impl.insert_system_timing.step("insert subphase timing");
      ++impl.buffered_writes;
    }
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::RecordRuntimeMetrics(SimulationContext &context) {
  if (!config_.runtime_metrics_enabled || context.jobs() == nullptr) {
    return;
  }

  if (!impl_->enqueue([tick = context.tick_count(),
                       stats = context.jobs()->stats(),
                       due = context.telemetry().systems_due,
                       skipped = context.telemetry().systems_skipped,
                       sampled_out = events_sampled_out_total_,
                       queue_depth_max = impl_->queue_depth_max.load(),
                       enqueued_tasks = impl_->enqueued_tasks.load(),
                       completed_tasks = impl_->completed_tasks.load(),
                       dropped_tasks = impl_->dropped_tasks.load(),
                       enqueue_wait_ns = impl_->enqueue_wait_ns.load(),
                       writer_busy_ns = impl_->writer_busy_ns.load()](Impl& impl) {
    auto *stmt = impl.insert_runtime_metrics.get();
    sqlite3_bind_int64(stmt, 1,
                       static_cast<sqlite3_int64>(tick));
    sqlite3_bind_int64(stmt, 2, static_cast<sqlite3_int64>(stats.worker_count));
    sqlite3_bind_int64(stmt, 3,
                       static_cast<sqlite3_int64>(stats.parallel_for_jobs));
    sqlite3_bind_int64(stmt, 4,
                       static_cast<sqlite3_int64>(stats.parallel_for_chunks));
    sqlite3_bind_int64(stmt, 5,
                       static_cast<sqlite3_int64>(stats.parallel_for_items));
    BindReal(stmt, 6,
             static_cast<double>(stats.main_thread_wait_ns) / 1'000'000.0);
    BindReal(stmt, 7, static_cast<double>(stats.worker_busy_ns) / 1'000'000.0);
    BindReal(stmt, 8, static_cast<double>(stats.worker_idle_ns) / 1'000'000.0);
    sqlite3_bind_int64(stmt, 9,
                       static_cast<sqlite3_int64>(stats.queue_depth_max));
    sqlite3_bind_int64(
        stmt, 10, static_cast<sqlite3_int64>(due));
    sqlite3_bind_int64(
        stmt, 11,
        static_cast<sqlite3_int64>(skipped));
    sqlite3_bind_int64(stmt, 12,
                       static_cast<sqlite3_int64>(queue_depth_max));
    sqlite3_bind_int64(stmt, 13,
                       static_cast<sqlite3_int64>(enqueued_tasks));
    sqlite3_bind_int64(stmt, 14,
                       static_cast<sqlite3_int64>(completed_tasks));
    sqlite3_bind_int64(stmt, 15,
                       static_cast<sqlite3_int64>(dropped_tasks));
    BindReal(stmt, 16,
             static_cast<double>(enqueue_wait_ns) / 1'000'000.0);
    BindReal(stmt, 17,
             static_cast<double>(writer_busy_ns) / 1'000'000.0);
    sqlite3_bind_int64(stmt, 18,
                       static_cast<sqlite3_int64>(sampled_out));
    impl.insert_runtime_metrics.step("insert runtime metrics");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::RecordReproductionFunnel(SimulationContext &context) {
  int juveniles = 0;
  int adults = 0;
  int energy_ok = 0;
  int timer_ok = 0;
  int ready = 0;
  int blocked_density = 0;
  int blocked_mate = 0;
  int blocked_energy = 0;
  int blocked_feeding = 0;

  auto &registry = context.registry();
  const std::uint64_t tick = context.tick_count();
  auto view = registry.view<ReproductionReadinessComponent>();
  for (auto entity : view) {
    const auto &snapshot = view.get<ReproductionReadinessComponent>(entity);
    if (snapshot.evaluation_tick != tick) {
      continue;
    }
    if (!snapshot.lifecycle_allowed) {
      ++juveniles;
      continue;
    }
    ++adults;
    if (!snapshot.density_allowed) {
      ++blocked_density;
    }
    if (snapshot.density_allowed && !snapshot.energy_ready) {
      ++blocked_energy;
    }
    energy_ok += BoolInt(snapshot.energy_ready);
    timer_ok += BoolInt(snapshot.timer_ready);
    if (snapshot.density_allowed && snapshot.energy_ready &&
        snapshot.timer_ready && !snapshot.feeding_ready) {
      ++blocked_feeding;
    }
    if (snapshot.ready) {
      ++ready;
    }
  }

  int attempts = std::max(0, ready - blocked_mate);
  int successes = 0;
  if (const auto *counters = context.world().population_event_counters()) {
    auto delta = [](std::uint64_t current, std::uint64_t &previous) {
      const std::uint64_t value =
          current >= previous ? current - previous : current;
      previous = current;
      return static_cast<int>(std::min<std::uint64_t>(
          value, static_cast<std::uint64_t>(std::numeric_limits<int>::max())));
    };
    (void)delta(counters->reproduction_energy_ok_total,
                prev_reproduction_energy_ok_total_);
    (void)delta(counters->reproduction_timer_ok_total,
                prev_reproduction_timer_ok_total_);
    (void)delta(counters->reproduction_ready_total,
                prev_reproduction_ready_total_);
    (void)delta(counters->reproduction_blocked_density_total,
                prev_reproduction_blocked_density_total_);
    blocked_mate = delta(counters->reproduction_blocked_mate_total,
                         prev_reproduction_blocked_mate_total_);
    (void)delta(counters->reproduction_blocked_energy_total,
                prev_reproduction_blocked_energy_total_);
    (void)delta(counters->reproduction_blocked_feeding_total,
                prev_reproduction_blocked_feeding_total_);
    attempts = delta(counters->reproduction_attempts_total,
                               prev_reproduction_attempts_total_);
    successes = delta(counters->reproduction_successes_total,
                                prev_reproduction_successes_total_);

  }

  if (!impl_->enqueue([tick, juveniles, adults, energy_ok, timer_ok, ready,
                       attempts, successes, blocked_density, blocked_mate,
                       blocked_energy, blocked_feeding](Impl& impl) {
    auto *stmt = impl.insert_funnel.get();
    sqlite3_bind_int64(stmt, 1,
                       static_cast<sqlite3_int64>(tick));
    sqlite3_bind_int(stmt, 2, juveniles);
    sqlite3_bind_int(stmt, 3, adults);
    sqlite3_bind_int(stmt, 4, energy_ok);
    sqlite3_bind_int(stmt, 5, timer_ok);
    sqlite3_bind_int(stmt, 6, ready);
    sqlite3_bind_int(stmt, 7, attempts);
    sqlite3_bind_int(stmt, 8, successes);
    sqlite3_bind_int(stmt, 9, blocked_density);
    sqlite3_bind_int(stmt, 10, blocked_mate);
    sqlite3_bind_int(stmt, 11, blocked_energy);
    sqlite3_bind_int(stmt, 12, blocked_feeding);
    impl.insert_funnel.step("insert reproduction funnel");
    ++impl.buffered_writes;
  }, config_.max_buffered_events)) {
    ++events_dropped_total_;
  }
}

void TelemetrySystem::DetectAnomalies(SimulationContext &context) {
  const double wall_ms = TotalFrameMs(context.telemetry());
  const std::size_t creatures = ComputeEnergyStats(context.registry()).count;

  auto emit_anomaly = [&](std::string_view code, std::string_view message,
                          const Json &payload) {
    const std::string payload_json = payload.dump();
    if (!impl_->enqueue([tick = context.tick_count(), code = std::string(code),
                         message = std::string(message), payload_json](Impl& impl) {
      auto *stmt = impl.insert_anomaly.get();
      sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
      BindText(stmt, 2, "warn");
      BindText(stmt, 3, code);
      BindText(stmt, 4, message);
      BindText(stmt, 5, payload_json);
      impl.insert_anomaly.step("insert anomaly");
      ++impl.buffered_writes;
    }, config_.max_buffered_events)) {
      ++events_dropped_total_;
    }
    record_event(TelemetryEventType::ANOMALY, context.tick_count(),
                 context.simulation_time(), 0, 0, 0, 0, "warn", payload_json);
    force_snapshot(std::string(code));
  };

  if (recent_tick_wall_ms_.size() >= 30) {
    std::vector<double> sorted = recent_tick_wall_ms_;
    std::sort(sorted.begin(), sorted.end());
    const double median = sorted[sorted.size() / 2];
    const double absolute_threshold_ms =
        config_.profile == TelemetryProfile::Forensic ? 10.0 : 25.0;
    if (median > 0.0 && wall_ms > median * 10.0 &&
        wall_ms > absolute_threshold_ms) {
      emit_anomaly("slow_tick", "tick wall time exceeded 10x rolling median",
                   Json{{"wall_ms", wall_ms}, {"median_ms", median}});
    }
  }
  recent_tick_wall_ms_.push_back(wall_ms);
  if (recent_tick_wall_ms_.size() > 60) {
    recent_tick_wall_ms_.erase(recent_tick_wall_ms_.begin());
  }

  if (recent_populations_.size() >= 10) {
    const std::size_t old = recent_populations_.front();
    if (old > 0 && creatures * 2 < old) {
      emit_anomaly(
          "population_drop",
          "population dropped by more than 50 percent over recent window",
          Json{{"old_population", old}, {"current_population", creatures}});
    }
  }
  recent_populations_.push_back(creatures);
  if (recent_populations_.size() > 10) {
    recent_populations_.erase(recent_populations_.begin());
  }
}

void TelemetrySystem::HandleError(std::string_view operation,
                                  std::string_view message) {
  if (config_.fail_on_db_error) {
    throw std::runtime_error(std::string(operation) + ": " +
                             std::string(message));
  }
  spdlog::warn("[TelemetrySystem] {} failed: {}", operation, message);
}

bool TelemetrySystem::ShouldCaptureSample(
    double rate, std::uint32_t entity_id) const noexcept {
  if (rate >= 1.0) {
    return true;
  }
  if (rate <= 0.0) {
    return false;
  }
  const std::uint32_t bucket =
      static_cast<std::uint32_t>(std::max(1.0, 1.0 / rate));
  return ((entity_id + static_cast<std::uint32_t>(tick_counter_)) % bucket) ==
         0;
}

} // namespace evolution::sim
