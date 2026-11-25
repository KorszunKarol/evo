// Two signal timescales, the two-mode wind and shared-background fold-change olfaction.
// Expected values: analysis/ecology_trails (Microcosm 2) and analysis/ecology_plumes.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <vector>

#include "evolution/sim/environment/scent_field.h"
#include "evolution/sim/scent_sensing.h"
#include "evolution/sim/scent_system.h"
#include "evolution/sim/state_digest.h"

namespace evolution::sim {
namespace {

constexpr int kPlumeSide = 40;
constexpr double kPlumeCell = 4.0;
constexpr double kPlumeAirStep = 0.1;
constexpr double kPlumeTick = 1.0 / 60.0;
constexpr double kSignalFullEmission = 0.0530806;  // units/s, ScentConfig::signal_emission_units_s
constexpr double kAirFloor = 0.00144815 * (1.0 - 0.8 * 0.5);

ScentAirGrid two_scale_grid() {
    const ScentConfig config{};
    ScentAirGrid air;
    air.reset(kPlumeSide, kPlumeSide, kPlumeCell, config.air_mixing_depth_m, config.air_diffusivity_m2_s,
              config.air_loss_half_life_s);
    air.set_channel_transport(AirChannel::Signal1, config.signal1_transport);
    air.set_channel_transport(AirChannel::Signal2, config.signal2_transport);
    return air;
}

double plume_ledger_error(const ScentAirGrid& air, AirChannel ch) {
    return std::abs(air.emitted(ch) - air.stock(ch) - air.lost(ch) - air.outflow(ch));
}

bool plume_all_nonnegative(const ScentAirGrid& air, AirChannel ch) {
    for (int iz = 0; iz < air.depth(); ++iz)
        for (int ix = 0; ix < air.width(); ++ix)
            if (!(air.cell_amount(ch, ix, iz) >= 0.0)) return false;
    return true;
}

/// Six equal 60 Hz deposits of `callers` co-located full-output callers after each air step,
/// for 60 s, sampled after the last deposits (the continuous arm of Microcosm 2).
ScentAirGrid continuous_callers(AirChannel ch, int callers, double ux, double uz, double& worst_ledger) {
    ScentAirGrid air = two_scale_grid();
    worst_ledger = 0.0;
    for (int step = 0; step < 600; ++step) {
        air.step(kPlumeAirStep, ux, uz);
        for (int tick = 0; tick < 6; ++tick)
            for (int k = 0; k < callers; ++k) air.deposit(ch, 82.0, 82.0, kSignalFullEmission * kPlumeTick);
        EXPECT_TRUE(plume_all_nonnegative(air, ch));
        worst_ledger = std::max(worst_ledger, plume_ledger_error(air, ch));
    }
    return air;
}

TEST(ScentPlumes, SharedCoefficientsReproduceTheSingleStencilBitForBit) {
    // The pre-channel-indexed scheme: one courant for all four channels, each substep sweeping
    // every channel before swapping. Same arithmetic order as ScentAirGrid::uniform_substep.
    const double D = 2.05, loss = std::numbers::ln2 / 20.0, ux = 3.0, uz = -2.0;
    const int n = kPlumeSide;
    const std::size_t cells = static_cast<std::size_t>(n * n);
    std::vector<double> q(4 * cells, 0.0), scratch(q.size(), 0.0);
    std::array<double, 4> lost{}, outflow{}, emitted{};
    ScentAirGrid air;
    air.reset(n, n, kPlumeCell, 1.0, D, 20.0);
    for (int t = 0; t < 300; ++t) {
        for (std::size_t c = 0; c < 4; ++c) {
            const double x = 30.0 + 0.3 * t + 9.0 * c, z = 70.0 + 0.1 * t;
            const double amount = 0.01 * (1.0 + c);
            air.deposit(static_cast<AirChannel>(c), x, z, amount);
            q[c * cells + static_cast<std::size_t>(std::floor(z / 4.0)) * n + static_cast<std::size_t>(std::floor(x / 4.0))] += amount;
            emitted[c] += amount;
        }
        air.step(kPlumeAirStep, ux, uz);
        const double courant = (std::abs(ux) + std::abs(uz)) * kPlumeAirStep / kPlumeCell +
                               4.0 * D * kPlumeAirStep / (kPlumeCell * kPlumeCell);
        const int substeps = std::max(1, static_cast<int>(std::ceil(courant / 0.9)));
        const double h = kPlumeAirStep / substeps;
        for (int s = 0; s < substeps; ++s) {
            const double ax = std::abs(ux) * h / kPlumeCell, az = std::abs(uz) * h / kPlumeCell;
            const double d = D * h / (kPlumeCell * kPlumeCell);
            const double keep = std::exp(-loss * h);
            const int up_x = ux >= 0.0 ? -1 : 1, up_z = uz >= 0.0 ? -1 : 1;
            for (std::size_t c = 0; c < 4; ++c) {
                const double* src = q.data() + c * cells;
                double* out = scratch.data() + c * cells;
                const auto at = [&](int ix, int iz) {
                    return (ix < 0 || iz < 0 || ix >= n || iz >= n) ? 0.0 : src[static_cast<std::size_t>(iz * n + ix)];
                };
                double edge = 0.0;
                for (int iz = 0; iz < n; ++iz) {
                    for (int ix = 0; ix < n; ++ix) {
                        const double self = at(ix, iz);
                        const double next = self * (1.0 - ax - az - 4.0 * d) + ax * at(ix + up_x, iz) +
                                            az * at(ix, iz + up_z) +
                                            d * (at(ix - 1, iz) + at(ix + 1, iz) + at(ix, iz - 1) + at(ix, iz + 1));
                        const bool down_x = ux >= 0.0 ? ix == n - 1 : ix == 0;
                        const bool down_z = uz >= 0.0 ? iz == n - 1 : iz == 0;
                        const int edges = (ix == 0) + (ix == n - 1) + (iz == 0) + (iz == n - 1);
                        edge += self * ((down_x ? ax : 0.0) + (down_z ? az : 0.0) + d * edges);
                        out[static_cast<std::size_t>(iz * n + ix)] = next;
                    }
                }
                double gone = 0.0;
                for (std::size_t i = 0; i < cells; ++i) {
                    const double kept = out[i] * keep;
                    gone += out[i] - kept;
                    out[i] = kept;
                }
                outflow[c] += edge;
                lost[c] += gone;
            }
            q.swap(scratch);
        }
    }
    StateDigestBuilder reference;
    reference.fields(n, n, kPlumeCell, 1.0, D, loss);
    for (std::size_t c = 0; c < 4; ++c) {
        const auto ch = static_cast<AirChannel>(c);
        EXPECT_EQ(air.emitted(ch), emitted[c]);
        EXPECT_EQ(air.lost(ch), lost[c]);
        EXPECT_EQ(air.outflow(ch), outflow[c]);
        for (int iz = 0; iz < n; ++iz)
            for (int ix = 0; ix < n; ++ix)
                ASSERT_EQ(air.cell_amount(ch, ix, iz), q[c * cells + static_cast<std::size_t>(iz * n + ix)]);
    }
    for (std::size_t i = 0; i < q.size(); ++i)
        if (q[i] != 0.0) reference.fields(i, q[i]);
    for (std::size_t c = 0; c < 4; ++c) reference.fields(emitted[c], lost[c], outflow[c]);
    StateDigestBuilder actual;
    air.append_state_digest(actual);
    EXPECT_EQ(actual.finish().hex(), reference.finish().hex());  // the digest layout is unchanged too
}

TEST(ScentSignals, UnitPulseStockEdgeLossAndSpreadAtSixtySeconds) {
    ScentAirGrid air = two_scale_grid();
    air.deposit(AirChannel::Signal1, 82.0, 82.0, 1.0);  // cell (20, 20)
    air.deposit(AirChannel::Signal2, 82.0, 82.0, 1.0);
    for (int step = 0; step < 600; ++step) {
        air.step(kPlumeAirStep, 0.0, 0.0);
        for (const auto ch : {AirChannel::Signal1, AirChannel::Signal2}) {
            ASSERT_TRUE(plume_all_nonnegative(air, ch));
            ASSERT_LT(plume_ledger_error(air, ch), 1e-9);
        }
    }
    const auto rms = [&](AirChannel ch) {
        double sum = 0.0, moment = 0.0;
        for (int iz = 0; iz < kPlumeSide; ++iz)
            for (int ix = 0; ix < kPlumeSide; ++ix) {
                const double a = air.cell_amount(ch, ix, iz);
                sum += a;
                moment += a * kPlumeCell * kPlumeCell * ((ix - 20) * (ix - 20) + (iz - 20) * (iz - 20));
            }
        return std::sqrt(moment / sum);
    };
    EXPECT_NEAR(air.stock(AirChannel::Signal1), 0.1249991, 1e-5);
    EXPECT_NEAR(air.stock(AirChannel::Signal2), 0.7006480, 1e-5);
    EXPECT_NEAR(air.outflow(AirChannel::Signal1), 0.0000010, 1e-6);
    EXPECT_NEAR(air.outflow(AirChannel::Signal2), 0.0068173, 1e-6);
    EXPECT_NEAR(rms(AirChannel::Signal1), 23.071, 0.01);
    EXPECT_NEAR(rms(AirChannel::Signal2), 36.932, 0.01);
    // Body odours keep the baseline transport.
    EXPECT_EQ(air.substeps(AirChannel::Plant, kPlumeAirStep, 1.5, 0.0), 1);
}

TEST(ScentSignals, OneCallerIsReadAtEightMetresButFiveAreNeededAtThirtyTwo) {
    // Observer at its channel's length downstream of the source, facing +x, nostrils +/- 0.15 m.
    double ledger = 0.0;
    const ScentAirGrid s1 = continuous_callers(AirChannel::Signal1, 1, 0.0, 0.0, ledger);
    EXPECT_LT(ledger, 1e-9);
    const double c1 = s1.concentration(AirChannel::Signal1, 90.0, 82.15);
    EXPECT_NEAR(c1, 0.0015733, 1e-7);
    EXPECT_NEAR(scent_receptor_response(c1, kAirReceptor, kFixedOlfactoryAcuity), 0.2476, 1e-3);

    std::array<double, 3> response{};
    const std::array<int, 3> callers{1, 4, 5};
    for (std::size_t i = 0; i < callers.size(); ++i) {
        const ScentAirGrid s2 = continuous_callers(AirChannel::Signal2, callers[i], 0.0, 0.0, ledger);
        EXPECT_LT(ledger, 1e-9);
        const double c = s2.concentration(AirChannel::Signal2, 114.0, 82.15);
        if (callers[i] == 1) {
            EXPECT_NEAR(c, 0.0002071, 1e-7);
        }
        response[i] = scent_receptor_response(c, kAirReceptor, kFixedOlfactoryAcuity);
    }
    EXPECT_EQ(response[0], 0.0);
    EXPECT_EQ(response[1], 0.0);
    EXPECT_GT(response[2], 0.0);
}

TEST(ScentSignals, ExtremeAndMixedParityWindsStayPositiveAndConservative) {
    const ScentAirGrid probe = two_scale_grid();
    EXPECT_EQ(probe.substeps(AirChannel::Signal1, kPlumeAirStep, 64.0, -16.0), 3);
    EXPECT_EQ(probe.substeps(AirChannel::Signal2, kPlumeAirStep, 64.0, -16.0), 1);
    EXPECT_EQ(probe.substeps(AirChannel::Signal1, kPlumeAirStep, 40.0, 0.0), 2);
    EXPECT_EQ(probe.substeps(AirChannel::Signal2, kPlumeAirStep, 40.0, 0.0), 1);

    double ledger = 0.0;
    const ScentAirGrid calm = continuous_callers(AirChannel::Signal2, 1, 0.0, 0.0, ledger);
    for (const auto& wind : {std::array<double, 2>{64.0, -16.0}, std::array<double, 2>{40.0, 0.0}}) {
        const ScentAirGrid s1 = continuous_callers(AirChannel::Signal1, 1, wind[0], wind[1], ledger);
        EXPECT_LT(ledger, 1e-9);
        EXPECT_GT(s1.stock(AirChannel::Signal1), 0.0);
        EXPECT_GT(s1.outflow(AirChannel::Signal1), 0.0);
        // The substrate-bound marker ignores the wind: its field is the calm one, bit for bit.
        const ScentAirGrid s2 = continuous_callers(AirChannel::Signal2, 1, wind[0], wind[1], ledger);
        EXPECT_LT(ledger, 1e-9);
        for (int iz = 0; iz < kPlumeSide; ++iz)
            for (int ix = 0; ix < kPlumeSide; ++ix)
                ASSERT_EQ(s2.cell_amount(AirChannel::Signal2, ix, iz), calm.cell_amount(AirChannel::Signal2, ix, iz));
        EXPECT_EQ(s2.outflow(AirChannel::Signal2), calm.outflow(AirChannel::Signal2));
        EXPECT_EQ(s2.lost(AirChannel::Signal2), calm.lost(AirChannel::Signal2));
    }
}

TEST(ScentPlumes, TwoModeWindIsDivergenceFreeAndConservative) {
    const TwoModeWind wind{};
    // Without diffusion or loss, zero discrete divergence keeps a uniform field uniform away from
    // the open edges (the edge deficit travels one cell per step: three steps, three cells).
    ScentAirGrid uniform;
    uniform.reset(kPlumeSide, kPlumeSide, kPlumeCell, 1.0, 0.0, 0.0);
    uniform.enable_two_mode_wind(wind);
    for (int iz = 0; iz < kPlumeSide; ++iz)
        for (int ix = 0; ix < kPlumeSide; ++ix)
            uniform.deposit(AirChannel::Plant, (ix + 0.5) * kPlumeCell, (iz + 0.5) * kPlumeCell, 1.0);
    for (const double t : {0.0, 1.3, 4.4}) {
        uniform.step_two_mode(kPlumeAirStep, t);
        for (int iz = 3; iz < kPlumeSide - 3; ++iz)
            for (int ix = 3; ix < kPlumeSide - 3; ++ix)
                ASSERT_NEAR(uniform.cell_amount(AirChannel::Plant, ix, iz), 1.0, 1e-12);
        EXPECT_LT(plume_ledger_error(uniform, AirChannel::Plant), 1e-9);
    }

    // One 2 kg emitter at (58, 82) for 70 s, six tick deposits per air step.
    const ScentConfig config{};
    ScentAirGrid air;
    air.reset(kPlumeSide, kPlumeSide, kPlumeCell, config.air_mixing_depth_m, config.air_diffusivity_m2_s,
              config.air_loss_half_life_s);
    air.enable_two_mode_wind(wind);
    EXPECT_EQ(air.substeps(AirChannel::Plant, kPlumeAirStep, 1.5375 * 1.35, 1.5375), 1);
    for (int step = 0; step < 700; ++step) {
        air.step_two_mode(kPlumeAirStep, step * kPlumeAirStep);
        for (int tick = 0; tick < 6; ++tick) air.deposit(AirChannel::Plant, 58.0, 82.0, 0.0538 * 2.0 * kPlumeTick);
        ASSERT_TRUE(plume_all_nonnegative(air, AirChannel::Plant));
        ASSERT_LT(plume_ledger_error(air, AirChannel::Plant), 1e-9);
    }
    // analysis/ecology_plumes/plume_memory_model.py field(12, 6): 2.0335% exported.
    EXPECT_NEAR(air.outflow(AirChannel::Plant) / air.emitted(AirChannel::Plant), 0.0203347, 1e-5);

    // The wind sensor reads the face velocities of the last step: at a row centre the x
    // component is that row's face speed, at a column centre the z component that column's.
    const double t = 699 * kPlumeAirStep;
    const double k = 2.0 * std::numbers::pi / wind.wavelength_m;
    const double theta = 2.0 * std::numbers::pi * t / wind.period_s;
    const int row = 17, column = 9;
    const double expected_ux =
        wind.speed_m_s * (1.0 + wind.cross_amplitude *
                                    (std::sin(k * kPlumeCell * (row + 1) - theta) - std::sin(k * kPlumeCell * row - theta)) /
                                    (kPlumeCell * k));
    const double expected_uz =
        -wind.speed_m_s * (std::cos(k * kPlumeCell * (column + 1) + theta) - std::cos(k * kPlumeCell * column + theta)) /
        (kPlumeCell * k);
    double ux = 0.0, uz = 0.0;
    air.two_mode_wind_at((column + 0.5) * kPlumeCell, (row + 0.5) * kPlumeCell, ux, uz);
    EXPECT_NEAR(ux, expected_ux, 1e-12);
    EXPECT_NEAR(uz, expected_uz, 1e-12);
}

TEST(ScentFoldChange, SharedBackgroundKeepsStereoOnASteadyGradient) {
    const double gamma = -std::expm1(-0.05 / 1.5);
    for (const double eps : {0.0, kAirFloor}) {
        float m = 0.0F;
        bool init = false;
        for (int n = 0; n < 600; ++n) {
            const FoldChangePair y = fold_change_step(0.003, 0.0015, eps, gamma, m, init);
            ASSERT_NEAR(y.left - y.right, std::log((0.003 + eps) / (0.0015 + eps)), 1e-12);
        }
        EXPECT_NEAR(m, 0.00225, 1e-9);
    }
}

TEST(ScentFoldChange, SwappingNostrilsSwapsOutputsExactly) {
    const double gamma = -std::expm1(-0.05 / 1.5);
    float m_a = 0.0F, m_b = 0.0F;
    bool init_a = false, init_b = false;
    for (int n = 0; n < 300; ++n) {
        const double cl = 0.002 * (1.0 + 0.5 * std::sin(n / 7.0)), cr = 0.0011 * (1.0 + 0.3 * std::cos(n / 5.0));
        const FoldChangePair a = fold_change_step(cl, cr, kAirFloor, gamma, m_a, init_a);
        const FoldChangePair b = fold_change_step(cr, cl, kAirFloor, gamma, m_b, init_b);
        ASSERT_EQ(a.left, b.right);
        ASSERT_EQ(a.right, b.left);
        ASSERT_EQ(m_a, m_b);
    }
}

TEST(ScentFoldChange, HundredfoldStrengthLeavesTheResponseUnchanged) {
    // Without a fixed floor (eps = 0), scaling concentrations and the initial background by the
    // same factor leaves y unchanged; the float background bounds the difference.
    const double gamma = -std::expm1(-0.05 / 1.5);
    std::vector<double> reference_left, reference_right;
    for (int s = 0; s < 9; ++s) {
        const double scale = std::pow(100.0, s / 8.0);
        float m = static_cast<float>(0.002 * scale);
        bool init = true;
        double max_error = 0.0;
        FoldChangePair y{};
        for (int tick = 0; tick < 600; ++tick) {
            const double mod = tick < 100 ? 1.0 + 0.4 * std::sin(tick / 12.0) : 1.0;
            y = fold_change_step(0.003 * mod * scale, 0.0015 * mod * scale, 0.0, gamma, m, init);
            if (s == 0) {
                reference_left.push_back(y.left);
                reference_right.push_back(y.right);
            } else {
                max_error = std::max({max_error, std::abs(y.left - reference_left[tick]),
                                      std::abs(y.right - reference_right[tick])});
            }
        }
        EXPECT_LT(max_error, 1e-5) << "scale " << scale;
        EXPECT_NEAR(y.left - y.right, std::numbers::ln2, 1e-12);
    }
}

TEST(ScentFoldChange, PortsGateBelowTheFloorAndMaskingFreezesTheBackground) {
    ScentConfig config{};
    config.fold_change_scent = true;
    ScentAirGrid air;
    air.reset(kPlumeSide, kPlumeSide, kPlumeCell, config.air_mixing_depth_m, config.air_diffusivity_m2_s,
              config.air_loss_half_life_s);
    const ScentFieldsView view{nullptr, &air, nullptr, &config};
    const Vec3 position{82.0, 0.0, 82.0};
    const Vec3 forward{1.0, 0.0, 0.0};
    std::array<float, kAirReceptorGroups> left{}, right{};

    AirOlfactionBackgroundComponent state{};
    compute_fold_change_air_receptors(&view, position, forward, 0.15, 0.05, state, left, right);
    for (std::size_t c = 0; c < kAirReceptorGroups; ++c) EXPECT_EQ(left[c] + right[c], 0.0F);  // clean air
    EXPECT_EQ(state.initialized, 0x0F);

    // Odour in the cell to the animal's left (+z): the left nostril reads 0.0375 x 2 / 16 = 0.0047
    // units/m^3, above the floor; the right reads none but shares the background, so it reports 0.5.
    air.deposit(AirChannel::Meat, 82.0, 86.5, 2.0);
    compute_fold_change_air_receptors(&view, position, forward, 0.15, 0.05, state, left, right);
    const auto meat = static_cast<std::size_t>(AirChannel::Meat);
    EXPECT_GT(left[meat], right[meat]);
    EXPECT_GT(right[meat], 0.0F);
    EXPECT_LT(left[meat], 1.0F);
    EXPECT_EQ(left[static_cast<std::size_t>(AirChannel::Plant)], 0.0F);

    config.mask_inputs = true;
    const AirOlfactionBackgroundComponent before = state;
    compute_fold_change_air_receptors(&view, position, forward, 0.15, 0.05, state, left, right);
    for (std::size_t c = 0; c < kAirReceptorGroups; ++c) {
        EXPECT_EQ(left[c], 0.0F);
        EXPECT_EQ(right[c], 0.0F);
        EXPECT_EQ(state.background[c], before.background[c]);
    }
    EXPECT_EQ(state.initialized, before.initialized);
}

}  // namespace
}  // namespace evolution::sim
