#include "telemetry_internal.h"

namespace evolution::sim {

std::string_view to_string(TelemetryProfile profile) noexcept {
  switch (profile) {
  case TelemetryProfile::Off:
    return "off";
  case TelemetryProfile::Summary:
    return "summary";
  case TelemetryProfile::Lean:
    return "lean";
  case TelemetryProfile::Sampled:
    return "sampled";
  case TelemetryProfile::Standard:
    return "standard";
  case TelemetryProfile::Forensic:
    return "forensic";
  case TelemetryProfile::Custom:
    return "custom";
  }
  return "unknown";
}

std::string_view to_string(TelemetryCaptureMode mode) noexcept {
  switch (mode) {
  case TelemetryCaptureMode::Off:
    return "off";
  case TelemetryCaptureMode::Important:
    return "important";
  case TelemetryCaptureMode::Sampled:
    return "sampled";
  case TelemetryCaptureMode::Always:
    return "always";
  }
  return "unknown";
}

std::string_view to_string(TelemetryEventType type) noexcept {
  switch (type) {
  case TelemetryEventType::SPECIES_CREATED:
    return "species_created";
  case TelemetryEventType::SPECIES_EXTINCT:
    return "species_extinct";
  case TelemetryEventType::ENTITY_SPAWN:
    return "entity_spawn";
  case TelemetryEventType::ENTITY_DEATH:
    return "entity_death";
  case TelemetryEventType::FEEDING_EVENT:
    return "feeding_event";
  case TelemetryEventType::BRAIN_OUTPUT:
    return "brain_output";
  case TelemetryEventType::BRAIN_OPTION_EVENT:
    return "brain_option_event";
  case TelemetryEventType::PATCH_MEMORY_EVENT:
    return "patch_memory_event";
  case TelemetryEventType::ACTUATION_APPLIED:
    return "actuation_applied";
  case TelemetryEventType::MOVEMENT_METRIC:
    return "movement_metric";
  case TelemetryEventType::GENOME_TRAITS:
    return "genome_traits";
  case TelemetryEventType::LINEAGE_LINK:
    return "lineage_link";
  case TelemetryEventType::TICK_SNAPSHOT:
    return "tick_snapshot";
  case TelemetryEventType::POPULATION_RESCUE:
    return "population_rescue";
  case TelemetryEventType::OVERPOPULATION_CULL:
    return "overpopulation_cull";
  case TelemetryEventType::REPRODUCTION_FUNNEL:
    return "reproduction_funnel";
  case TelemetryEventType::OFFSPRING_MATURED:
    return "offspring_matured";
  case TelemetryEventType::OFFSPRING_COLD_START:
    return "offspring_cold_start";
  case TelemetryEventType::OFFSPRING_FIRST_FEED:
    return "offspring_first_feed";
  case TelemetryEventType::DRINK_EVENT:
    return "drink_event";
  case TelemetryEventType::PATCH_EVENT:
    return "patch_event";
  case TelemetryEventType::ANOMALY:
    return "anomaly";
  case TelemetryEventType::FORAGING_VISIT:
    return "foraging_visit";
  }
  return "unknown";
}

std::string_view to_string(DeathCause cause) noexcept {
  switch (cause) {
  case DeathCause::STARVATION:
    return "starvation";
  case DeathCause::OLD_AGE:
    return "old_age";
  case DeathCause::PREDATION:
    return "predation";
  case DeathCause::DEHYDRATION:
    return "dehydration";
  case DeathCause::PLANT_TOXIN:
    return "plant_toxin";
  case DeathCause::PLANT_THORNS:
    return "plant_thorns";
  case DeathCause::UNKNOWN:
    return "unknown";
  case DeathCause::DISEASE:
    return "disease";
  }
  return "unknown";
}

TelemetryConfig resolve_telemetry_config(TelemetryConfig config) {
  if (!config.enabled || config.profile == TelemetryProfile::Off) {
    if (std::getenv("SIM_TELEMETRY_TIMING_ONLY") != nullptr) {
      config.enabled = true;
      config.tick_metrics_mode = TelemetryCaptureMode::Always;
      config.system_timing_mode = TelemetryCaptureMode::Always;
      config.event_mode = TelemetryCaptureMode::Off;
      config.entity_snapshot_interval_ticks = 0;
      return config;
    }
    config.enabled = false;
    config.tick_metrics_mode = TelemetryCaptureMode::Off;
    config.system_timing_mode = TelemetryCaptureMode::Off;
    config.event_mode = TelemetryCaptureMode::Off;
    config.entity_snapshot_interval_ticks = 0;
    config.plant_snapshot_sample_rate = 0.0;
    config.debug_event_sample_rate = 0.0;
    config.feeding_event_sample_rate = 0.0;
    config.brain_trace_sample_rate = 0.0;
    config.movement_trace_sample_rate = 0.0;
    return config;
  }

  if (config.profile == TelemetryProfile::Lean ||
      config.profile == TelemetryProfile::Summary) {
    config.tick_metrics_mode = TelemetryCaptureMode::Always;
    config.system_timing_mode = config.profile == TelemetryProfile::Lean
                                    ? TelemetryCaptureMode::Off
                                    : TelemetryCaptureMode::Always;
    config.event_mode = TelemetryCaptureMode::Important;
    config.entity_snapshot_interval_ticks = 0;
    config.plant_snapshot_sample_rate = 0.0;
    config.debug_event_sample_rate = 0.0;
    config.feeding_event_sample_rate = 0.0;
    config.brain_trace_sample_rate = 0.0;
    config.movement_trace_sample_rate = 0.0;
    if (config.profile == TelemetryProfile::Lean) {
      config.runtime_metrics_enabled = false;
    }
    config.flush_interval_ticks = std::max<std::uint64_t>(config.flush_interval_ticks, 4096);
    config.max_buffered_events = std::max<std::uint64_t>(config.max_buffered_events, 200000);
  } else if (config.profile == TelemetryProfile::Standard ||
             config.profile == TelemetryProfile::Sampled) {
    config.tick_metrics_mode = TelemetryCaptureMode::Always;
    config.system_timing_mode = TelemetryCaptureMode::Always;
    config.event_mode = TelemetryCaptureMode::Sampled;
    if (config.entity_snapshot_interval_ticks == 0) {
      config.entity_snapshot_interval_ticks = 100;
    }
    config.plant_snapshot_sample_rate =
        std::clamp(config.plant_snapshot_sample_rate, 0.0, 1.0);
    config.debug_event_sample_rate =
        std::clamp(config.debug_event_sample_rate, 0.0, 1.0);
    config.feeding_event_sample_rate =
        std::clamp(config.feeding_event_sample_rate, 0.0, 1.0);
    config.brain_trace_sample_rate =
        std::max(0.0, config.brain_trace_sample_rate);
    config.movement_trace_sample_rate =
        std::max(0.0, config.movement_trace_sample_rate);
  } else if (config.profile == TelemetryProfile::Forensic) {
    config.tick_metrics_mode = TelemetryCaptureMode::Always;
    config.system_timing_mode = TelemetryCaptureMode::Always;
    config.event_mode = TelemetryCaptureMode::Always;
    config.entity_snapshot_interval_ticks = 10;
    config.plant_snapshot_sample_rate = 1.0;
    config.debug_event_sample_rate = 1.0;
    config.feeding_event_sample_rate = 1.0;
    config.brain_trace_sample_rate = 1.0;
    config.movement_trace_sample_rate = 1.0;
  }

  config.plant_snapshot_sample_rate =
      std::clamp(config.plant_snapshot_sample_rate, 0.0, 1.0);
  config.debug_event_sample_rate =
      std::clamp(config.debug_event_sample_rate, 0.0, 1.0);
  config.feeding_event_sample_rate =
      std::clamp(config.feeding_event_sample_rate, 0.0, 1.0);
  config.rare_event_competition_threshold =
      std::max(0.0, config.rare_event_competition_threshold);
  config.rare_event_damage_threshold =
      std::max(0.0, config.rare_event_damage_threshold);
  config.brain_trace_sample_rate =
      std::clamp(config.brain_trace_sample_rate, 0.0, 1.0);
  config.movement_trace_sample_rate =
      std::clamp(config.movement_trace_sample_rate, 0.0, 1.0);
  if (config.flush_interval_ticks == 0) {
    config.flush_interval_ticks = 60;
  }
  if (config.max_buffered_events == 0) {
    config.max_buffered_events = 10000;
  }
  return config;
}

} // namespace evolution::sim
