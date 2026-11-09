#include "evolution/genetics/rng.h"
#include "evolution/sim/disease_system.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <vector>

#include <nlohmann/json.hpp>

// Small, deliberately homogeneous controls for the production disease kernel.
// These remove movement, food, births and unrelated mortality. They measure
// necessary conditions for the ecological claims; they do not stand in for a
// product-world demonstration of those claims.
namespace {
using namespace evolution::sim;
using Json = nlohmann::json;
constexpr std::size_t population = 512;
constexpr std::size_t generations = 2000;

double susceptibility(std::uint32_t antigen, const ImmunityComponent& host,
                      const DiseaseConfig& config) {
    return (1.0 - disease_recognition(antigen, host, nullptr, config)) *
        (1.0 - std::clamp(config.investment_resistance * host.investment, 0.0, 1.0));
}

Json sir_control(DiseaseConfig config) {
    // Question: does the production infectivity kernel obey the renewal-model
    // final-size identity? Prediction: R0=2 gives ~79.7% infected at S0=.999.
    // Recovered hosts are absorbing here, as required by the SIR control. In
    // the product, imperfect four-antigen memory permits later reinfections.
    constexpr double dt = 0.05;
    constexpr double initial_infected = 0.001;
    constexpr double target_r0 = 2.0;
    const ImmunityComponent host{{0U, 0U}, 0.2F};
    PathogenStrain strain{0xAAAAAAAAU, 0.35F, 1.0F, 1, 0};
    const double recognition = disease_recognition(strain.antigen, host, nullptr, config);
    std::vector<double> kernel;
    double load = config.initial_load;
    double age = 0.0;
    for (std::size_t step = 0; step < 20000; ++step) {
        const auto next = advance_infection(load, age, recognition, host.investment, dt, config);
        kernel.push_back(next.integrated_load);
        load = next.load;
        age += next.elapsed;
        if (next.recovered) break;
    }
    if (kernel.size() == 20000) throw std::runtime_error("SIR kernel did not recover");
    const double burden = std::accumulate(kernel.begin(), kernel.end(), 0.0);
    const double q = susceptibility(strain.antigen, host, config);
    config.transmission_max *= target_r0 /
        (q * disease_transmission_rate(strain, config) * burden);
    const double beta = disease_transmission_rate(strain, config);
    const double measured_r0 = q * beta * burden;
    std::vector<double> incident{initial_infected};
    double susceptible = 1.0 - initial_infected;
    for (std::size_t step = 0; step < 10000; ++step) {
        double infectious_integral = 0.0;
        const auto count = std::min(kernel.size(), incident.size());
        for (std::size_t age_index = 0; age_index < count; ++age_index) {
            infectious_integral += kernel[age_index] * incident[step - age_index];
        }
        const double cases = susceptible * -std::expm1(-q * beta * infectious_integral);
        susceptible -= cases;
        incident.push_back(cases);
        if (step > kernel.size() && infectious_integral < 1e-14) break;
    }
    double lo = 0.0, hi = (1.0 - initial_infected) / measured_r0;
    for (int iteration = 0; iteration < 100; ++iteration) {
        const double mid = (lo + hi) * 0.5;
        const double residual = mid - (1.0 - initial_infected) *
            std::exp(-measured_r0 * (1.0 - mid));
        if (residual < 0.0) lo = mid; else hi = mid;
    }
    const double expected = (lo + hi) * 0.5;
    const double error = std::abs(expected - susceptible);
    return {{"dt", dt}, {"recovery_seconds", age}, {"integrated_load", burden},
        {"measured_R0", measured_r0}, {"final_susceptible", susceptible},
        {"final_size_equation_susceptible", expected}, {"absolute_error", error},
        {"tolerance", 0.001}, {"pass", error < 0.001},
        {"boundary", "absorbing recovered state; homogeneous renewal control, not spatial ECS"}};
}

std::size_t select_parent(const std::vector<double>& cumulative,
                          evolution::genetics::Pcg32& rng) {
    const double sample = rng.next_unit() * cumulative.back();
    return std::min<std::size_t>(std::lower_bound(cumulative.begin(), cumulative.end(), sample) -
        cumulative.begin(), cumulative.size() - 1);
}

Json receptor_selection(DiseaseConfig config) {
    // Question: do unrestricted 32-bit antigens retain antagonistic specialists?
    // Prediction: selection finds antigens poorly recognized by BOTH hosts.
    // Host frequency changes by differential disease energy loss followed by
    // replacement from survivors. No desired frequency trajectory is supplied.
    const std::array<ImmunityComponent, 2> hosts{{{{0U, 0U}, 0.2F},
                                                {{0xFFFFFFFFU, 0xFFFFFFFFU}, 0.2F}}};
    config.virulence_mutation_sd = 0.0;
    config.transmissibility_mutation_sd = 0.0;
    std::array<double, 33> burden{};
    for (unsigned bits = 0; bits <= 32; ++bits) {
        const auto antigen = bits == 32 ? 0U : static_cast<std::uint32_t>(0xFFFFFFFFULL >> bits);
        const double r = disease_recognition(antigen, hosts[0], nullptr, config);
        const auto step = advance_infection(config.initial_load, 0.0, r,
            hosts[0].investment, 1000.0, config);
        if (!step.recovered) throw std::runtime_error("receptor-selection kernel did not recover");
        burden[bits] = step.integrated_load;
    }
    std::vector<PathogenStrain> strains(population, {0xFFFFFFFFU, 0.35F, 1.0F, 1, 0});
    std::vector<PathogenStrain> offspring(population);
    std::vector<double> cumulative(population);
    evolution::genetics::Pcg32 rng(0x524544515545454EULL);
    double fraction_a = 0.8;
    double min_after_burn = 1.0, max_after_burn = 0.0;
    double frequency_sum = 0.0, frequency_sq_sum = 0.0;
    std::size_t crossings = 0;
    Json trajectory = Json::array();
    for (std::size_t generation = 0; generation < generations; ++generation) {
        std::array<double, 2> pressure{};
        double fitness_sum = 0.0;
        double match_sum = 0.0;
        for (std::size_t index = 0; index < population; ++index) {
            const auto& strain = strains[index];
            const unsigned matches = antigen_match(strain.antigen, 0U);
            match_sum += matches;
            const double beta = disease_transmission_rate(strain, config);
            const double fitness_a = susceptibility(strain.antigen, hosts[0], config) *
                burden[matches] * beta;
            const double fitness_b = susceptibility(strain.antigen, hosts[1], config) *
                burden[32 - matches] * beta;
            pressure[0] += fitness_a;
            pressure[1] += fitness_b;
            fitness_sum += fraction_a * fitness_a + (1.0 - fraction_a) * fitness_b;
            cumulative[index] = fitness_sum;
        }
        const double surviving_a = fraction_a * std::exp(-0.01 * pressure[0] / population);
        const double surviving_b = (1.0 - fraction_a) * std::exp(-0.01 * pressure[1] / population);
        const double next_fraction = surviving_a / (surviving_a + surviving_b);
        if (generation >= 500) {
            min_after_burn = std::min(min_after_burn, next_fraction);
            max_after_burn = std::max(max_after_burn, next_fraction);
            frequency_sum += next_fraction;
            frequency_sq_sum += next_fraction * next_fraction;
            if ((fraction_a - 0.5) * (next_fraction - 0.5) < 0.0) ++crossings;
        }
        fraction_a = next_fraction;
        if (generation % 10 == 0) {
            trajectory.push_back({{"generation", generation}, {"host_A", fraction_a},
                {"mean_antigen_match_A", match_sum / population},
                {"mean_antigen_match_B", 32.0 - match_sum / population},
                {"disease_pressure_A", pressure[0] / population},
                {"disease_pressure_B", pressure[1] / population}});
        }
        for (std::size_t index = 0; index < population; ++index) {
            offspring[index] = mutate_pathogen(strains[select_parent(cumulative, rng)], config,
                evolution::genetics::derive_seed(0x524544515545454EULL, generation, 1,
                    static_cast<std::uint32_t>(index)));
        }
        strains.swap(offspring);
    }
    double generalist_fraction = 0.0, mean_min_match = 0.0;
    for (const auto& strain : strains) {
        const unsigned a = antigen_match(strain.antigen, hosts[0].receptors[0]);
        const unsigned b = 32 - a;
        mean_min_match += std::min(a, b) / static_cast<double>(population);
        if (a < 24 && b < 24) generalist_fraction += 1.0 / population;
    }
    const double mean = frequency_sum / (generations - 500);
    const double sd = std::sqrt(std::max(0.0, frequency_sq_sum / (generations - 500) - mean * mean));
    return {{"pathogen_population", population}, {"generations", generations},
        {"initial_host_A", 0.8}, {"final_host_A", fraction_a},
        {"host_A_min_after_500", min_after_burn}, {"host_A_max_after_500", max_after_burn},
        {"host_A_sd_after_500", sd}, {"crossings_of_half_after_500", crossings},
        {"final_generalist_fraction", generalist_fraction}, {"mean_min_receptor_match", mean_min_match},
        {"specialist_mean_susceptibility", 0.5 * (susceptibility(0U, hosts[0], config) +
            susceptibility(0U, hosts[1], config))},
        {"generalist_mean_susceptibility", 0.5 * (susceptibility(0xAAAAAAAAU, hosts[0], config) +
            susceptibility(0xAAAAAAAAU, hosts[1], config))},
        {"trajectory", trajectory},
        {"boundary", "two heritable host types; disease-loss selection and survivor replacement; no spatial ecology"}};
}

double energetic_lifetime_burden(float virulence, double energy_budget,
                                 double recognition, const DiseaseConfig& config) {
    double age = 0.0, load = config.initial_load, burden = 0.0;
    const double dt = static_cast<double>(config.cadence_ticks) / 60.0;
    for (std::size_t tick = 0; tick < 20000; ++tick) {
        const auto next = advance_infection(load, age, recognition, 0.2, dt, config);
        energy_budget = std::max(0.0, energy_budget - virulence * config.max_energy_drain * next.integrated_load);
        // DiseaseSystem admits contact sources only while energy remains
        // positive after this update. Match that production eligibility rule,
        // including the omitted terminal cadence interval.
        if (energy_budget <= 0.0) return burden;
        burden += next.integrated_load;
        load = next.load;
        age += next.elapsed;
        if (next.recovered) return burden;
    }
    throw std::runtime_error("virulence kernel did not terminate");
}

Json virulence_selection(DiseaseConfig config) {
    // Question: does mutation-selection converge from both ends to the same
    // interior optimum? Prediction: only budgets for which mortality shortens
    // infectiousness can favor an interior v. Well-fed hosts favor maximal v.
    config.antigen_bit_mutation = 0.0;
    config.transmissibility_mutation_sd = 0.0;
    const ImmunityComponent host{{0U, 0U}, 0.2F};
    const double recognition = disease_recognition(0xAAAAAAAAU, host, nullptr, config);
    Json results = Json::array();
    for (const double budget : {2.0, 10.0, 60.0}) {
        constexpr std::size_t grid = 1000;
        std::vector<double> opportunity(grid + 1);
        for (std::size_t point = 0; point <= grid; ++point) {
            PathogenStrain strain{0xAAAAAAAAU, static_cast<float>(point) / grid, 1.0F, 1, 0};
            opportunity[point] = disease_transmission_rate(strain, config) *
                energetic_lifetime_burden(strain.virulence, budget, recognition, config);
        }
        const auto optimum = std::max_element(opportunity.begin(), opportunity.end());
        Json starts = Json::array();
        for (const float initial : {0.05F, 0.95F}) {
            std::vector<PathogenStrain> strains(population, {0xAAAAAAAAU, initial, 1.0F, 1, 0});
            std::vector<PathogenStrain> offspring(population);
            std::vector<double> cumulative(population);
            evolution::genetics::Pcg32 rng(0x564952554C454E43ULL);
            double late_mean = 0.0;
            Json trajectory = Json::array();
            for (std::size_t generation = 0; generation < generations; ++generation) {
                double sum = 0.0, mean = 0.0;
                for (std::size_t index = 0; index < population; ++index) {
                    const double point = strains[index].virulence * grid;
                    const auto low = std::min<std::size_t>(static_cast<std::size_t>(point), grid);
                    const auto high = std::min(low + 1, grid);
                    sum += std::lerp(opportunity[low], opportunity[high], point - low);
                    cumulative[index] = sum;
                    mean += static_cast<double>(strains[index].virulence) / population;
                }
                if (generation >= generations - 200) late_mean += mean / 200;
                if (generation % 50 == 0) trajectory.push_back({{"generation", generation}, {"mean_v", mean}});
                for (std::size_t index = 0; index < population; ++index) {
                    offspring[index] = mutate_pathogen(strains[select_parent(cumulative, rng)], config,
                        evolution::genetics::derive_seed(0x564952554C454E43ULL, generation, 1,
                            static_cast<std::uint32_t>(index)));
                }
                strains.swap(offspring);
            }
            double final_mean = 0.0;
            for (const auto& strain : strains) final_mean += static_cast<double>(strain.virulence) / population;
            starts.push_back({{"initial_v", initial}, {"final_mean_v", final_mean},
                {"mean_v_last_200", late_mean}, {"trajectory", trajectory}});
        }
        results.push_back({{"available_energy", budget}, {"grid_optimum_v",
            static_cast<double>(optimum - opportunity.begin()) / grid},
            {"optimum_transmission_opportunity", *optimum}, {"starts", starts}});
    }
    return {{"pathogen_population", population}, {"generations", generations},
        {"within_host_dt", static_cast<double>(config.cadence_ticks) / 60.0}, {"budget_sweep", results},
        {"boundary", "production recovery and energetic source eligibility; no feeding, basal drain or unrelated mortality"}};
}
} // namespace

int main() {
    try {
        DiseaseConfig config;
        const auto sir = sir_control(config);
        const Json report{{"SIR", sir}, {"receptor_selection", receptor_selection(config)},
            {"virulence_selection", virulence_selection(config)}};
        std::cout << report.dump(2) << '\n';
        return sir.at("pass").get<bool>() ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
