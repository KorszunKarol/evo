#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "evolution/sim/components/core.h"

namespace evolution::sim {

class StateDigestBuilder;

/// Transport of one air channel: eddy diffusivity, loss half-life and the share of the wind that
/// carries it (1 airborne, 0 bound to the substrate it was laid on but smelled from the air).
struct AirChannelTransport {
    double diffusivity_m2_s{2.05};
    double loss_half_life_s{20.0};
    double wind_weight{1.0};
};

/// Two-mode divergence-free wind (analysis/ecology_plumes): stream function
/// psi(x, z, t) = U z + (U / k) [a sin(k z - theta) + cos(k x + theta)], k = 2 pi / wavelength,
/// theta = 2 pi t / period + phase. Defaults are the navigation setting Pe_16 = U 16 m / D = 12
/// at D = 2.05 m^2/s, T = 6 s, where a 4 m grid resolves intermittent plume contact.
struct TwoModeWind {
    double speed_m_s{1.5375};
    double period_s{6.0};
    double wavelength_m{80.0};
    double cross_amplitude{0.35};
    double phase_rad{0.0};
};

/// Scent v1 (goals/advisors/2026-11-13_scent_v1_spec.md). Off by default; EVOL_SCENT=1.
struct ScentConfig {
    bool enabled{false};
    double trail_cell_m{1.0};
    /// 20 s: trails detectable ~30 m (23-39 m by acuity) behind a 1 m/s prey (analysis/scent_v1).
    double trail_half_life_s{20.0};
    /// Body odour per kg of body mass per second, split between plant and meat by recent diet:
    /// founder prey dissipation 0.107 EU/s over mean mass 2.0 kg (analysis/scent_v1/RESULTS.md).
    double emission_per_kg_s{0.0538};
    /// No trail is laid in water deeper than this.
    double max_trail_water_depth_m{0.3};
    /// Time constant of the meat-intake record that sets the meat share of body odour.
    double meat_memory_s{60.0};

    // Airborne odour (phase B): 4 m cells, a fixed mixing depth, a regional wind.
    bool air_enabled{true};
    double air_cell_m{4.0};
    /// Effective depth the odour mixes through; concentration = amount per area / depth.
    double air_mixing_depth_m{1.0};
    /// Body odour emitted to the air per kg per second (a separate secretion from the trail).
    double air_emission_per_kg_s{0.0538};
    /// Explicit eddy diffusivity on top of the donor-cell scheme's own longitudinal smearing.
    double air_diffusivity_m2_s{2.05};
    /// Effective vertical loss (unresolved upward mixing), as a half-life.
    double air_loss_half_life_s{20.0};
    double air_step_s{0.1};
    /// Regional wind: each Cartesian component an Ornstein-Uhlenbeck process.
    double wind_sigma_m_s{1.5};
    double wind_tau_s{300.0};
    double wind_update_s{1.0};

    // Sensing and signals (phase C).
    /// Founders get the scent brain layout (176 inputs, 18 outputs).
    bool founder_inputs{true};
    /// Founders' scent inputs carry weak, correctly mapped steering weights (else unwired).
    bool founder_seeded{false};
    /// Scent inputs read as zero (the masked treatment); fields and emission are unchanged.
    bool mask_inputs{false};
    /// Signal odour emitted per second at full output (detectable ~25 m downwind at 1 m/s).
    double signal_emission_units_s{0.0530806};
    /// Energy per second at full output, 10% of the founder prey basal rate (per channel).
    double signal_cost_eu_s{0.00921824};

    /// Two signal timescales (EVOL_TWO_SCALE_SIGNALS, analysis/ecology_trails B). With
    /// lambda = ln2 / t_half and D = l^2 lambda: Signal1 an airborne local cue of calm length 8 m,
    /// Signal2 a wind-free persistent marker of length 32 m on the traffic half-life. Off, every
    /// air channel uses the body-odour transport above.
    bool two_scale_signals{false};
    AirChannelTransport signal1_transport{2.218071, 20.0, 1.0};
    AirChannelTransport signal2_transport{5.914856, 120.0, 0.0};
    /// The air moves under the two-mode wind instead of the uniform OU wind (EVOL_INTERMITTENT_WIND).
    bool intermittent_wind{false};
    TwoModeWind two_mode_wind{};
    /// Air receptors report fold change against one background per odour shared by both nostrils
    /// (EVOL_FOLD_CHANGE_SCENT, analysis/ecology_plumes); ground receptors are unchanged.
    bool fold_change_scent{false};
    double fold_change_tau_s{1.5};
};

/// Airborne channels: body odours plus two brain-emitted signals.
enum class AirChannel : std::uint8_t { Plant = 0, Meat = 1, Signal1 = 2, Signal2 = 3 };
inline constexpr std::size_t kAirChannelCount = 4;

/// Regional wind entering the map: (Ux, Uz) each an exact-discretised OU process on a fixed
/// schedule, from its own RNG stream (no biological draws).
class RegionalWind {
public:
    void reset(std::uint64_t seed, double sigma, double tau_s, double update_s);
    /// Advances to `sim_time` in fixed update steps.
    void advance_to(double sim_time);
    [[nodiscard]] double ux() const noexcept { return ux_; }
    [[nodiscard]] double uz() const noexcept { return uz_; }
    void append_state_digest(StateDigestBuilder& digest) const;

private:
    [[nodiscard]] double standard_normal() noexcept;
    std::uint64_t seed_{0};
    std::uint64_t draws_{0};
    double sigma_{0.0}, tau_s_{1.0}, update_s_{1.0};
    double next_update_time_{0.0};
    double ux_{0.0}, uz_{0.0};
};

/// Airborne odour: amount per ground area `q` on a coarse grid, carried by the wind with
/// donor-cell upwind fluxes, explicit diffusion and an effective vertical loss, each channel with
/// its own coefficients. Positivity holds by substepping each channel so that its outgoing
/// Courant weight sum B = (|w Ux| + |w Uz|) h/dx + 4 D h/dx^2 <= 0.9. Reads are pure; the ledger
/// books emitted, lost (vertical) and outflow per channel.
class ScentAirGrid {
public:
    /// Every channel gets (diffusivity, loss half-life, wind weight 1) and the uniform wind.
    void reset(int width, int depth, double cell_size, double mixing_depth_m, double diffusivity,
               double loss_half_life_s);
    void set_channel_transport(AirChannel channel, const AirChannelTransport& transport);
    /// From now on step_two_mode() moves the field and two_mode_wind_at() reads the wind.
    void enable_two_mode_wind(const TwoModeWind& wind);
    [[nodiscard]] bool empty() const noexcept { return q_.empty(); }
    [[nodiscard]] int width() const noexcept { return width_; }
    [[nodiscard]] int depth() const noexcept { return depth_; }
    [[nodiscard]] double cell_size() const noexcept { return cell_size_; }

    /// Adds `amount` to the cell containing (x, z); off-map positions use the edge cell.
    void deposit(AirChannel channel, double x, double z, double amount);
    /// Moves the field forward by `dt` under the uniform wind (ux, uz).
    void step(double dt, double ux, double uz);
    /// Moves the field forward by `dt` under the two-mode wind evaluated at `time_s`.
    void step_two_mode(double dt, double time_s);

    [[nodiscard]] bool two_mode_wind() const noexcept { return two_mode_; }
    /// Two-mode wind at (x, z) from the face velocities of the last step: the x component
    /// interpolated between row centres, the z component between column centres; pure.
    void two_mode_wind_at(double x, double z, double& ux, double& uz) const noexcept;
    /// Substeps one step of `dt` takes for `channel` under the uniform wind (ux, uz).
    [[nodiscard]] int substeps(AirChannel channel, double dt, double ux, double uz) const noexcept;

    /// Concentration (amount / m^3) at (x, z), bilinear over cell centres; pure.
    [[nodiscard]] double concentration(AirChannel channel, double x, double z) const noexcept;
    [[nodiscard]] double cell_amount(AirChannel channel, int ix, int iz) const noexcept;
    [[nodiscard]] double stock(AirChannel channel) const noexcept;
    [[nodiscard]] double emitted(AirChannel channel) const noexcept { return emitted_[static_cast<std::size_t>(channel)]; }
    [[nodiscard]] double lost(AirChannel channel) const noexcept { return lost_[static_cast<std::size_t>(channel)]; }
    [[nodiscard]] double outflow(AirChannel channel) const noexcept { return outflow_[static_cast<std::size_t>(channel)]; }

    void append_state_digest(StateDigestBuilder& digest) const;

private:
    [[nodiscard]] std::size_t index(int ix, int iz) const noexcept {
        return static_cast<std::size_t>(iz) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(ix);
    }
    [[nodiscard]] int substep_count(std::size_t channel, double dt, double max_abs_ux, double max_abs_uz) const noexcept;
    /// Runs `substeps` calls of substep(src, dst) on one channel, ping-ponging between its q_ and
    /// scratch_ slices, and leaves the result in q_.
    template <typename Substep>
    void advance_channel(std::size_t channel, int count, Substep&& substep);
    void uniform_substep(std::size_t channel, double h, double ux, double uz, const double* q, double* out);
    void two_mode_substep(std::size_t channel, double h, const double* q, double* out);
    void update_two_mode_faces(double time_s);
    /// True when the channels differ from one another or from the uniform-wind baseline.
    [[nodiscard]] bool extended_transport() const noexcept;

    int width_{0};
    int depth_{0};
    double cell_size_{4.0};
    double mixing_depth_{1.0};
    std::array<double, kAirChannelCount> diffusivity_{};
    std::array<double, kAirChannelCount> loss_rate_{};
    std::array<double, kAirChannelCount> wind_weight_{};
    /// Amount (not per area) per cell, channel-major: q_[c * cells + i].
    std::vector<double> q_{};
    std::vector<double> scratch_{};
    std::array<double, kAirChannelCount> emitted_{}, lost_{}, outflow_{};

    bool two_mode_{false};
    TwoModeWind two_mode_wind_{};
    double two_mode_time_s_{0.0};
    /// Two-mode face velocities: x velocity of every x face in row iz (it varies only with z) and
    /// z velocity of every z face in column ix (only with x), so each cell's divergence is zero.
    std::vector<double> face_ux_{};
    std::vector<double> face_uz_{};
};

/// Body-odour channels laid on the ground. Signals (air only) come with the air field.
enum class TrailChannel : std::uint8_t { Plant = 0, Meat = 1 };
inline constexpr std::size_t kTrailChannelCount = 2;

/// Ground trails: odour per cell, deposited along the path an animal walked, decaying
/// exponentially and never spreading. Each cell stores its value at `last_tick`; reads decay it
/// analytically to the query tick without writing, so sensing order, snapshots and audits
/// cannot change the state. Only deposit() writes.
class ScentTrailGrid {
public:
    void reset(int width, int depth, double cell_size, double half_life_s, double fixed_dt);

    [[nodiscard]] bool empty() const noexcept { return cells_.empty(); }
    [[nodiscard]] int width() const noexcept { return width_; }
    [[nodiscard]] int depth() const noexcept { return depth_; }
    [[nodiscard]] double cell_size() const noexcept { return cell_size_; }

    /// Odour per m^2 at a world position (x, z) at `tick`, bilinear over cell centres; pure.
    [[nodiscard]] double sample(TrailChannel channel, double x, double z, std::uint64_t tick) const noexcept;
    /// One cell's odour amount at `tick`; pure.
    [[nodiscard]] double cell_value(TrailChannel channel, int ix, int iz, std::uint64_t tick) const noexcept;

    /// Spreads `amount` over the cells the segment from `from` to `to` crosses, in proportion to
    /// the length inside each cell (a point deposit when the segment is shorter than 1e-6 m).
    void deposit_segment(TrailChannel channel, const Vec3& from, const Vec3& to, double amount,
                         std::uint64_t tick);

    /// Odour on the grid at `tick` (pure) and everything ever deposited. Decayed = deposited - stock.
    [[nodiscard]] double stock(TrailChannel channel, std::uint64_t tick) const noexcept;
    [[nodiscard]] double deposited(TrailChannel channel) const noexcept {
        return deposited_[static_cast<std::size_t>(channel)];
    }

    void append_state_digest(StateDigestBuilder& digest) const;

private:
    struct Cell {
        std::array<double, kTrailChannelCount> value{};
        std::uint64_t last_tick{0};
    };
    [[nodiscard]] double decay_factor(std::uint64_t from_tick, std::uint64_t to_tick) const noexcept;
    void add_to_cell(int ix, int iz, std::size_t channel, double amount, std::uint64_t tick);

    int width_{0};
    int depth_{0};
    double cell_size_{1.0};
    double decay_per_tick_{0.0};  ///< lambda * fixed_dt
    std::vector<Cell> cells_{};
    std::array<double, kTrailChannelCount> deposited_{};
};

}  // namespace evolution::sim
