// Tier 2, directional cue discovery. Run with CONDITION SEED SIMULATED_MINUTES [--sham].
// The fixed food schedule and the plume use no information about creature performance.
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>
#include <unordered_set>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "evolution/genetics/brain_affinity.h"
#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"
#include "evolution/sim/energy_economy.h"
#include "evolution/sim/lifecycle_update_system.h"
#include "evolution/sim/environment/plant_spatial_query.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/scent_sensing.h"
#include "evolution/sim/scent_system.h"

namespace {
using namespace evolution::sim;
namespace genetics = evolution::genetics;
using Json = nlohmann::json;
using GenomeId = genetics::GenomeId;
constexpr int kWidth = 54;
constexpr int kPatches = 6;
constexpr int kPatchTicks = 45 * 60;
constexpr double kPatchEnergy = 260.0;
constexpr double kNitrogenPerEu = 0.02;

SimulationConfig SerialConfig() {
    SimulationConfig config;
    config.jobs.serial_mode = true;
    config.performance.capture_runtime_metrics = false;
    return config;
}

SimulationScenario ArenaScenario(std::uint64_t seed, bool frozen, bool affinity) {
    SimulationScenario s{};
    auto& env = s.environment;
    env.terrain.width_cells = env.terrain.height_cells = kWidth + 1;
    env.terrain.elevation_scale = 0.0;
    env.soil.width_cells = env.soil.height_cells = (kWidth + 1) / 2;
    env.biome.width_cells = env.biome.height_cells = kWidth + 1;
    env.water.width_cells = env.water.height_cells = kWidth + 1;
    env.water.river_depth_scale = 0.0;
    env.plants.initial_count = 0;
    s.genome_seed = seed;
    s.reproduction_seed = seed ^ 0x524550524fULL;
    s.initial_population = 64;
    s.initial_brain_kind = affinity ? InitialBrainKind::Affinity : InitialBrainKind::Any;
    s.founder_carnivores = 0;
    s.carnivores_allowed = false;
    s.asexual_fallback = false;
    s.freeze_evolution = frozen;
    s.scripted_drives = s.courtship_action = false;
    s.ray_food_sense = true;
    s.enable_food_payoff_sensors = s.enable_patch_sensors = s.enable_patch_food_gradient_sensors = false;
    s.enable_personal_patch_memory = false;
    s.enable_population_system = s.enable_species_index = false;
    s.telemetry.enabled = false;
    s.telemetry.profile = TelemetryProfile::Off;
    s.vision_interval_ticks = s.brain_interval_ticks = 6;
    s.enable_feeding_debug = false;
    s.scent.enabled = s.scent.air_enabled = s.scent.founder_inputs = true;
    s.scent.founder_seeded = false;
    s.scent.air_cell_m = 2.0;
    s.scent.air_diffusivity_m2_s = 6.0;
    s.scent.air_loss_half_life_s = 15.0;
    s.scent.wind_sigma_m_s = 0.0;
    s.scent.emission_per_kg_s = s.scent.air_emission_per_kg_s = 0.0;
    s.scent.signal_emission_units_s = 0.0;
    return s;
}

class PatchSupply final : public ISystem {
public:
    PatchSupply(ScentSystem& scent, std::uint64_t seed, bool sham) : scent_(scent), rng_(seed), sham_(sham) {
        patches_.fill(entt::null);
    }
    std::string_view name() const override { return "arena_patch_supply"; }
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override {
        std::ostringstream rng_state;
        rng_state << rng_;
        digest.fields(rng_state.str(), patches_, sham_);
        return StateDigestCoverage::Covered;
    }
    void tick(SimulationContext& ctx) override {
        auto& r = ctx.registry();
        auto& ledger = ctx.world().energy_economy();
        for (int i = 0; i < kPatches; ++i) {
            auto& e = patches_[i];
            if (ctx.tick_count() == 0 || (ctx.tick_count() + i * (kPatchTicks / kPatches)) % kPatchTicks == 0) {
                if (r.valid(e)) {
                    const auto& p = r.get<PlantComponent>(e);
                    ledger.record_storage_effect(EnergyFlowKind::PlantCleanupExport, -p.energy);
                    ledger.record_nitrogen_export(p.nitrogen);
                    r.destroy(e);
                }
                // One asynchronous finite food pulse per 18 x 27 m tile per cycle (~7% contact coverage).
                const double x = (i % 3) * 18 + 3.0 + rng_() % 12;
                const double z = (i / 3) * 27 + 4.0 + rng_() % 19;
                e = ctx.world().create_entity();
                r.emplace<TransformComponent>(e).position = {x, 0.0, z};
                auto& p = r.emplace<PlantComponent>(e);
                p.energy = p.max_energy = kPatchEnergy;
                p.nitrogen = kNitrogenPerEu * p.energy;
                p.radius = 1.5;
                p.growth_rate = 0;
                r.emplace<PlantTraitsComponent>(e); // soft, edible tissue
                ledger.record_storage_effect(EnergyFlowKind::ExternalInput, p.energy);
                ledger.record_external_nitrogen_input(p.nitrogen);
            }
            if (r.valid(e) && r.get<PlantComponent>(e).alive && r.get<PlantComponent>(e).energy > 0.0) {
                Vec3 pos = r.get<TransformComponent>(e).position;
                if (sham_) {
                    pos.x = std::fmod(pos.x + kWidth / 2.0, kWidth);
                    pos.z = std::fmod(pos.z + kWidth / 2.0, kWidth);
                }
                scent_.deposit_air(AirChannel::Signal1, pos, 0.15 * ctx.fixed_dt());
            }
        }
    }

private:
    ScentSystem& scent_;
    std::mt19937_64 rng_;
    bool sham_;
    std::array<entt::entity, kPatches> patches_;
};

class MaskFoodVision final : public ISystem {
    std::string_view name() const override { return "arena_food_mask"; }
    void tick(SimulationContext& ctx) override {
        // Hide the entire visual snapshot. Plant hits also influence occlusion, the raw ray
        // fraction used by the empowerment input, and the distant-food aggregate.
        ctx.perception().clear();
    }
};

double ReferenceTurn(double lateral) { return std::clamp(32.0 * lateral, -1.0, 1.0); }

struct InferenceCost {
    double microseconds{};
    std::uint64_t updates{}, animal_ticks{};
};

// What the bilateral Signal1 receptors actually report during the run (read-only).
struct CueStats {
    std::uint64_t samples{}, in_plume{}, informative{}, agrees{};
    double abs_contrast{}, presence{};
};

class ArenaDecisions final : public ISystem {
public:
    ArenaDecisions(bool reference, InferenceCost& cost, CueStats& cue) : reference_(reference), cost_(cost), cue_(cue) {}
    std::string_view name() const override { return "arena_decisions"; }
    void tick(SimulationContext& ctx) override {
        for (const auto& t : ctx.telemetry().system_timings)
            if (t.system_name == "brain_inference") cost_.microseconds += t.duration_ms * 1000.0;
        auto& r = ctx.registry();
        for (auto [e, intent, transform, heading] :
             r.view<FeedingIntent, TransformComponent, HeadingComponent>().each()) {
            ++cost_.animal_ticks;
            auto& d = ctx.decisions().get_or_create(e);
            if (d.fresh_this_tick) ++cost_.updates;
            if (auto* emission = r.try_get<SignalEmissionComponent>(e)) emission->signal1 = emission->signal2 = 0.0f;
            if (!d.valid) continue;
            if (d.fresh_this_tick) SampleCue(ctx, transform.position, heading.forward);
            bool contact = false;
            ctx.world().plant_spatial_index()->for_each_entity_in_radius(
                r, transform.position, intent.reach + 2.0, [&](entt::entity plant, double distance_sq) {
                    const auto& p = r.get<PlantComponent>(plant);
                    const double reach = intent.reach + p.radius;
                    contact |= p.alive && p.energy > 0 && distance_sq <= reach * reach;
                });
            // Identical contact-eat reflex in every arm. Only the reference overrides navigation.
            d.eat = contact;
            if (reference_ && d.fresh_this_tick) {
                std::array<double, kScentFeatureCount> inputs{};
                ScentReceptorComponent receptors{};
                compute_scent_features(r.ctx().find<ScentFieldsView>(), transform.position, heading.forward, 0.15,
                                       ctx.tick_count(), receptors, inputs);
                d.turn = ReferenceTurn(inputs[13]);
                d.throttle = d.desired_speed = 0.35;
                d.strafe = d.brake = 0.0;
                d.jump = false;
            }
            if (contact) {
                d.turn = d.throttle = d.desired_speed = d.strafe = 0.0;
                d.brake = 1.0;
                d.jump = false;
            }
        }
    }

private:
    // Contrast after lateral inhibition and whether its sign points toward the nearest live food.
    void SampleCue(SimulationContext& ctx, const Vec3& p, const Vec3& f) {
        std::array<float, kScentReceptorGroups> l{}, rr{};
        float wf = 0, wl = 0;
        compute_bilateral_scent_receptors(ctx.registry().ctx().find<ScentFieldsView>(), p, f, 0.15,
                                          ctx.tick_count(), l, rr, wf, wl);
        constexpr auto g = static_cast<std::size_t>(AirChannel::Signal1) + 2;
        const double contrast = l[g] - rr[g], presence = 0.5 * (l[g] + rr[g]);
        ++cue_.samples;
        if (presence <= 0) return;
        ++cue_.in_plume;
        cue_.abs_contrast += std::abs(contrast);
        cue_.presence += presence;
        double best = std::numeric_limits<double>::max(), side = 0;
        for (auto [e, plant, t] : ctx.registry().view<PlantComponent, TransformComponent>().each()) {
            if (!plant.alive || plant.energy <= 0) continue;
            const double dx = t.position.x - p.x, dz = t.position.z - p.z, d2 = dx * dx + dz * dz;
            if (d2 < best) best = d2, side = -f.z * dx + f.x * dz;
        }
        if (std::abs(contrast) < 1e-3 || side == 0) return;
        ++cue_.informative;
        cue_.agrees += (contrast > 0) == (side > 0);
    }

    bool reference_;
    InferenceCost& cost_;
    CueStats& cue_;
};

struct Probe {
    double turn, mean, lateral, temporal;
};

// Rebuild the same neutral phenotype with identical entity ID, pose and recurrence in each fork.
// Cardinal headings keep cell-centre interpolation symmetric for the two reflected sources.
Probe FirstTurn(genetics::GenomeStorage& genomes, GenomeId id, int axis, double amount, int side, bool reference) {
    SimulationApp app(SerialConfig());
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->carnivores_allowed = tuning->scripted_drives = tuning->enable_food_payoff_sensors = false;
    tuning->enable_patch_sensors = tuning->enable_patch_food_gradient_sensors = false;
    app.world().set_evolution_tuning(std::move(tuning));
    auto& r = app.registry();
    const auto e = app.world().create_entity();
    const auto result = genetics::PhenotypeBuilder::build(id, r, e, genomes, &app.world());
    if (!result.ok) throw std::runtime_error(result.msg);
    // Express the adult gate vector for a standardized adult first decision.
    auto& life = r.get<LifecycleComponent>(e);
    const auto* stages = genomes.get(id)->life_stages();
    for (unsigned i = 0; i < stages->size(); ++i) {
        const auto* stage = stages->Get(i);
        if (!stage->reproduction_allowed()) continue;
        life.age = stage->age();
        break;
    }
    auto& metabolism = r.get<MetabolismComponent>(e);
    metabolism.energy = 0.5 * life.base_max_energy;
    app.scheduler().add_system(FramePhase::Decide, std::make_unique<LifecycleUpdateSystem>(genomes));
    constexpr std::array<Vec3, 4> headings{{{1, 0, 0}, {0, 0, 1}, {-1, 0, 0}, {0, 0, -1}}};
    const Vec3 h = headings[axis], p{4.5, 0.0, 4.5};
    r.get<HeadingComponent>(e).forward = h;
    r.get<TransformComponent>(e).position = p;
    ScentConfig scent{};
    ScentAirGrid air;
    air.reset(9, 9, 1, 1, 0, 0);
    air.deposit(AirChannel::Signal1, p.x - side * h.z, p.z + side * h.x, amount);
    auto& fields = r.ctx().emplace<ScentFieldsView>(nullptr, &air, nullptr, &scent);
    std::array<double, kScentFeatureCount> features{};
    ScentReceptorComponent neutral{};
    compute_scent_features(&fields, p, h, 0.15, 0, neutral, features);
    app.scheduler().add_system(FramePhase::Decide,
                               std::make_unique<BrainInferenceSystem>(genomes, BrainInferenceSystem::Timing{}));
    app.tick();
    const auto* d = app.ai_state().decisions.try_get(e);
    if (!d || !d->fresh_this_tick) throw std::runtime_error("missing first decision");
    return {reference ? ReferenceTurn(features[13]) : d->turn, features[12], features[13], features[14]};
}

// One line per probed genome: Signal1L affinities, developed edges from ports 35/36, and the probe turn.
void DumpSignal1Wiring(genetics::GenomeStorage& genomes, GenomeId id, const Probe& probe) {
    const auto* brain = genomes.get(id)->affinity();
    if (brain == nullptr) return;
    const auto compiled = genetics::CompileAffinityBrain(*brain);
    Json edges = Json::array();
    for (std::size_t j = 0; j + 1 < compiled.row_ptr.size(); ++j)
        for (auto k = compiled.row_ptr[j]; k < compiled.row_ptr[j + 1]; ++k) {
            const auto& e = compiled.edges[k];
            if (e.src == 35 || e.src == 36) edges.push_back({e.src, int(j), int(e.channel), e.w0});
        }
    const std::size_t dim = brain->affinity_dim();
    Json tx = Json::array();
    for (std::size_t c = 0; c < dim; ++c) tx.push_back(brain->in_tx()->Get(35 * dim + c));
    std::cerr << Json{{"genome", id}, {"theta", brain->theta()}, {"in_tx35", tx}, {"edges", edges},
                      {"turn", probe.turn}, {"lateral", probe.lateral}}.dump()
              << '\n';
}

double Median(std::vector<std::size_t> values) {
    std::sort(values.begin(), values.end());
    return 0.5 * (values[(values.size() - 1) / 2] + values[values.size() / 2]);
}

void Evaluate(Json& row, const SimulationApp& app, genetics::GenomeStorage& genomes, std::uint64_t seed,
              bool reference) {
    const auto& r = app.registry();
    std::vector<std::pair<EntityStableId, GenomeId>> descendants, all;
    std::vector<std::size_t> sizes;
    std::uint64_t links = 0, hidden = 0;
    std::size_t max_links = 0, max_hidden = 0;
    for (auto [e, stable, handle, brain, lineage] :
         r.view<EntityStableIdComponent, GenomeHandleComponent, BrainComponent, LineageComponent>().each()) {
        all.emplace_back(stable.id, handle.id);
        if (lineage.generation > 0) descendants.emplace_back(stable.id, handle.id);
        sizes.push_back(genomes.serialized(handle.id).size());
        links += brain.connections;
        max_links = std::max(max_links, std::size_t(brain.connections));
        std::size_t individual_hidden = 0;
        const auto* gptr = genomes.get(handle.id);
        if (gptr->brain_kind() == evolution::genome::BrainKind::Affinity) {
            individual_hidden = brain.hidden_units;
        } else if (const auto* mods = gptr->modules()) {
            for (const auto* module : *mods)
                if (const auto* neat = module->neat())
                    for (const auto* node : *neat->nodes())
                        individual_hidden += node->type() == evolution::genome::NodeType::Hidden;
        }
        hidden += individual_hidden;
        max_hidden = std::max(max_hidden, individual_hidden);
    }
    row["final_pop"] = all.size();
    row["surviving_descendants"] = descendants.size();
    row["median_genome_bytes"] = sizes.empty() ? Json(nullptr) : Json(Median(sizes));
    row["max_genome_bytes"] = sizes.empty() ? Json(nullptr) : Json(*std::max_element(sizes.begin(), sizes.end()));
    row["max_links"] = sizes.empty() ? Json(nullptr) : Json(max_links);
    row["max_neat_hidden"] = sizes.empty() ? Json(nullptr) : Json(max_hidden);
    row["mean_links"] = sizes.empty() ? Json(nullptr) : Json(double(links) / sizes.size());
    row["mean_neat_hidden"] = sizes.empty() ? Json(nullptr) : Json(double(hidden) / sizes.size());
    auto& pool = descendants.empty() ? all : descendants;
    std::sort(pool.begin(), pool.end());
    std::mt19937_64 rng(seed ^ 0x50524f4245ULL);
    std::shuffle(pool.begin(), pool.end(), rng);
    if (pool.size() > 64) pool.resize(64);
    int left = 0, right = 0;
    double abs_turn = 0;
    const bool dump = std::getenv("EVOL_ARENA_DUMP") != nullptr;
    for (const auto& [stable, id] : pool) {
        const int axis = rng() % 4;
        // A lateral nostril receives 15% of the adjacent cell. Above receptor floor, below saturation.
        const double amount = 0.012 + 0.035 * std::generate_canonical<double, 53>(rng);
        const auto l = FirstTurn(genomes, id, axis, amount, 1, reference);
        const auto rr = FirstTurn(genomes, id, axis, amount, -1, reference);
        if (!reference && row.at("condition") == "frozen" && l.turn != rr.turn)
            throw std::runtime_error("clone responded to the unwired cue");
        if (l.mean != rr.mean || l.temporal != rr.temporal || l.lateral != -rr.lateral || l.lateral <= 0)
            throw std::runtime_error("probe plume failed exact receptor reflection");
        left += l.turn > 1e-6;
        right += rr.turn < -1e-6;
        abs_turn += std::abs(l.turn);
        if (dump) DumpSignal1Wiring(genomes, id, l);
    }
    row["probe_abs_turn"] = pool.empty() ? Json(nullptr) : Json(abs_turn / pool.size());
    row["probe_pairs"] = pool.size();
    for (const auto& [key, n] :
         std::array<std::pair<const char*, double>, 4>{{{"acc_left", double(left)},
                                                        {"acc_right", double(right)},
                                                        {"min_side", double(std::min(left, right))},
                                                        {"mean_acc", 0.5 * (left + right)}}})
        row[key] = pool.empty() ? Json(nullptr) : Json(n / pool.size());
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 4 || argc > 6)
            throw std::runtime_error(
                "Usage: brain_evolvability_arena evolving|frozen|reference SEED MINUTES [--sham] [--affinity]");
        const std::string condition = argv[1];
        if (condition != "evolving" && condition != "frozen" && condition != "reference")
            throw std::runtime_error("unknown condition");
        bool sham = false;
        bool affinity = false;
        for (int i = 4; i < argc; ++i) {
            const std::string_view opt = argv[i];
            if (opt == "--sham") sham = true;
            else if (opt == "--affinity") affinity = true;
            else throw std::runtime_error("unknown option");
        }
        std::uint64_t seed{};
        const std::string_view seed_arg = argv[2], duration_arg = argv[3];
        const auto [end, ec] = std::from_chars(seed_arg.begin(), seed_arg.end(), seed);
        std::size_t parsed = 0;
        const double minutes = std::stod(argv[3], &parsed);
        if (ec != std::errc{} || end != seed_arg.end() || parsed != duration_arg.size() || !std::isfinite(minutes) ||
            minutes * 3600 < 1 || minutes * 3600 > std::numeric_limits<int>::max())
            throw std::runtime_error("invalid seed or duration");
        spdlog::set_level(spdlog::level::err);
        genetics::GenomeStorage genomes;
        SimulationApp app(SerialConfig());
        const bool reference = condition == "reference";
        auto s = ArenaScenario(seed, condition != "evolving", affinity);
        // Install the scenario's scent system here so the patch source can deposit directly into it.
        auto setup = s;
        setup.initial_population = 0;
        setup.scent.enabled = false;
        setup_scenario(app, genomes, setup);
        seed_initial_population(app.registry(), app.world(), genomes, s);
        const std::uint32_t expected_inputs = affinity ? kBilateralInputCount : kScentLayoutInputCount;
        std::unordered_set<GenomeId> founder_genomes;
        for (auto [e, brain, handle, life, diet] :
             app.registry().view<BrainComponent, GenomeHandleComponent, LifecycleComponent, DietComponent>().each()) {
            if (!life.reproduction_allowed || diet.type != DietType::Herbivore ||
                brain.input_count != expected_inputs)
                throw std::runtime_error("invalid arena founder: repro=" + std::to_string(life.reproduction_allowed) +
                                         " diet=" + std::to_string(static_cast<int>(diet.type)) +
                                         " inputs=" + std::to_string(brain.input_count) +
                                         " expected=" + std::to_string(expected_inputs) +
                                         " kind=" + std::to_string(static_cast<int>(brain.kind)));
            founder_genomes.insert(handle.id);
        }
        if (app.registry().view<BrainComponent>().size() != s.initial_population)
            throw std::runtime_error("missing founders");
        auto scent = std::make_unique<ScentSystem>(s.scent, kWidth + 1, kWidth + 1, app.fixed_dt(), seed);
        scent->publish(app.registry());
        app.scheduler().add_system(FramePhase::WorldUpdate,
                                   std::make_unique<PatchSupply>(*scent, seed ^ 0x5041544348ULL, sham));
        app.scheduler().add_system(FramePhase::Physics, std::move(scent));
        app.scheduler().add_system(FramePhase::RefreshDerivedState, std::make_unique<MaskFoodVision>());
        InferenceCost cost;
        CueStats cue;
        app.scheduler().add_system(FramePhase::Decide, std::make_unique<ArenaDecisions>(reference, cost, cue));
        const auto ticks = std::llround(minutes * 3600);
        app.run_for_steps(ticks);
        const double animal_minutes = cost.animal_ticks * app.fixed_dt() / 60.0;
        const auto& economy = *app.world().energy_economy().frame();
        Json row{{"condition", condition},
                 {"brain", affinity ? "affinity" : "legacy"},
                 {"seed", seed},
                 {"ticks", ticks},
                 {"sham", sham},
                 {"births", app.world().population_event_counters()->births_total},
                 {"animal_minutes", animal_minutes},
                 {"assimilated_per_herbivore_min", economy.cumulative_assimilated_energy / animal_minutes},
                 {"inference_updates", cost.updates},
                 {"brain_us_per_entity", cost.microseconds / cost.updates},
                 {"cue_in_plume", double(cue.in_plume) / std::max<std::uint64_t>(1, cue.samples)},
                 {"cue_abs_contrast", cue.abs_contrast / std::max<std::uint64_t>(1, cue.in_plume)},
                 {"cue_presence", cue.presence / std::max<std::uint64_t>(1, cue.in_plume)},
                 {"cue_agrees_with_food", double(cue.agrees) / std::max<std::uint64_t>(1, cue.informative)}};
        if (s.freeze_evolution) {
            for (auto [e, handle] : app.registry().view<GenomeHandleComponent>().each())
                if (!founder_genomes.contains(handle.id))
                    throw std::runtime_error("non-founder genome in clone control");
        }
        Evaluate(row, app, genomes, seed, reference);
        StateDigestBuilder digest;
        for (auto& sections :
             {digest_registry_state(app.registry()), digest_live_ai_state(app.registry(), app.ai_state()),
              digest_environment_state(app.world()), digest_world_control_state(app.world()),
              app.scheduler().state_digests()})
            for (const auto& section : sections)
                digest.fields(section.name, section.digest.first, section.digest.second);
        row["digest"] = digest.finish().hex();
        std::cout << row.dump() << '\n';
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
