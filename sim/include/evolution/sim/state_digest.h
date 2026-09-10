#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include <entt/entt.hpp>

namespace evolution::sim {

struct RuntimeAiState;
class SimulationWorld;

// A regression fingerprint, not a cryptographic identity or a save-game format.
struct StateDigest {
    std::uint64_t first{0};
    std::uint64_t second{0};
    bool operator==(const StateDigest&) const = default;
    [[nodiscard]] std::string hex() const;
};

// Canonical typed values only: never hash object padding, addresses, capacities,
// or container bucket order. Floating point values retain their exact IEEE bits,
// including signed zero and NaN payloads, for same-build deterministic checks.
class StateDigestBuilder {
public:
    template <typename T>
        requires (std::is_integral_v<T> || std::is_enum_v<T>)
    void add(T value) {
        if constexpr (std::is_enum_v<T>) {
            add(static_cast<std::underlying_type_t<T>>(value));
        } else if constexpr (std::is_same_v<T, bool>) {
            byte(value ? 1 : 0);
        } else {
            auto bits = static_cast<std::make_unsigned_t<T>>(value);
            for (std::size_t i = 0; i < sizeof(T); ++i) {
                byte(static_cast<std::uint8_t>(bits & 0xffU));
                bits >>= 8U;
            }
        }
    }

    void add(float value) { add(std::bit_cast<std::uint32_t>(value)); }
    void add(double value) { add(std::bit_cast<std::uint64_t>(value)); }
    void add(std::string_view value) {
        add(static_cast<std::uint64_t>(value.size()));
        for (unsigned char c : value) byte(c);
    }
    void add(const std::string& value) { add(std::string_view(value)); }

    template <typename T, std::size_t N>
    void add(const std::array<T, N>& values) { add(std::span<const T>(values)); }

    template <typename T, std::size_t N>
    void add(const T (&values)[N]) { add(std::span<const T>(values)); }

    template <typename T>
    void add(const std::vector<T>& values) {
        add(static_cast<std::uint64_t>(values.size()));
        for (const T& value : values) add(value);
    }

    template <typename T, std::size_t Extent>
    void add(std::span<T, Extent> values) {
        add(static_cast<std::uint64_t>(values.size()));
        for (const auto& value : values) add(value);
    }

    template <typename T>
        requires (!std::is_arithmetic_v<T> && !std::is_enum_v<T>)
    void add(const T& value) { append_state_digest(*this, value); }

    template <typename... T>
    void fields(const T&... values) {
        add(static_cast<std::uint64_t>(sizeof...(T)));
        (add(values), ...);
    }

    [[nodiscard]] StateDigest finish() const noexcept { return state_; }

private:
    void byte(std::uint8_t value) noexcept {
        state_.first = (state_.first ^ value) * 1099511628211ULL;
        state_.second ^= value;
        state_.second = std::rotl(state_.second, 5) * 0x9e3779b185ebca87ULL;
    }
    StateDigest state_{14695981039346656037ULL, 0x6a09e667f3bcc909ULL};
};

struct AdaptiveControlConfig;
void append_state_digest(StateDigestBuilder& digest, const AdaptiveControlConfig& config);
struct EcologicalSelectionConfig;
void append_state_digest(StateDigestBuilder& digest, const EcologicalSelectionConfig& config);
struct PlantWaterEcologyConfig;
void append_state_digest(StateDigestBuilder& digest, const PlantWaterEcologyConfig& config);
struct CreatureHydrationConfig;
void append_state_digest(StateDigestBuilder& digest, const CreatureHydrationConfig& config);
struct PrimaryProductionConfig;
void append_state_digest(StateDigestBuilder& digest, const PrimaryProductionConfig& config);
struct PatchEcologyConfig;
void append_state_digest(StateDigestBuilder& digest, const PatchEcologyConfig& config);

struct NamedStateDigest {
    std::string name;
    StateDigest digest;
    bool operator==(const NamedStateDigest&) const = default;
};

// Completed-tick ECS verification. Component presence, every declared field,
// entity handles and storage iteration order are included. Unknown populated
// component pools fail closed. World services and system-private state are NOT
// covered by this function; callers must include their owner digests separately.
[[nodiscard]] std::vector<NamedStateDigest> digest_registry_state(const entt::registry& registry);
[[nodiscard]] std::vector<NamedStateDigest> digest_live_ai_state(
    const entt::registry& registry, const RuntimeAiState& ai);
// Soil/terrain/water/biome, plant species, ecological memory and patch fields.
// Other world services and system-private state still require separate coverage.
[[nodiscard]] std::vector<NamedStateDigest> digest_environment_state(const SimulationWorld& world);

// Population/adaptive controllers, evolution/selection configuration and stable IDs.
[[nodiscard]] std::vector<NamedStateDigest> digest_world_control_state(const SimulationWorld& world);

}  // namespace evolution::sim
