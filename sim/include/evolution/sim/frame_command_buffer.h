#pragma once

#include <algorithm>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/sim/simulation_world.h"

namespace evolution::sim {

class FrameCommandBuffer {
public:
    using RegistryMutation = std::function<void(entt::registry&)>;
    using DestroyCallback = std::function<void(entt::registry&, entt::entity)>;
    using SpawnMaterializer = std::function<bool(entt::registry&, entt::entity)>;

    explicit FrameCommandBuffer(entt::registry* immediate_registry = nullptr)
        : immediate_registry_(immediate_registry) {}

    [[nodiscard]] bool deferred() const noexcept { return immediate_registry_ == nullptr; }
    [[nodiscard]] bool empty() const noexcept {
        return registry_mutations_.empty() && destroy_commands_.empty() &&
               plant_spawns_.empty() && creature_spawns_.empty();
    }

    void set_immediate_registry(entt::registry* registry) noexcept { immediate_registry_ = registry; }

    void queue_registry_mutation(RegistryMutation mutation) {
        if (!mutation) {
            return;
        }
        if (immediate_registry_ != nullptr) {
            mutation(*immediate_registry_);
            return;
        }
        registry_mutations_.push_back(std::move(mutation));
    }

    void queue_destroy(entt::entity entity, DestroyCallback callback = {}) {
        if (entity == entt::null) {
            return;
        }
        if (immediate_registry_ != nullptr) {
            if (!immediate_registry_->valid(entity)) {
                return;
            }
            if (callback) {
                callback(*immediate_registry_, entity);
            }
            if (immediate_registry_->valid(entity)) {
                immediate_registry_->destroy(entity);
            }
            return;
        }
        destroy_commands_.push_back(DestroyCommand{
            .entity = entity,
            .callback = std::move(callback),
            .order = next_order_++,
        });
    }

    void queue_plant_spawn(SpawnMaterializer materialize) {
        if (!materialize) {
            return;
        }
        if (immediate_registry_ != nullptr) {
            const entt::entity entity = SimulationWorld::create_entity(*immediate_registry_);
            if (!materialize(*immediate_registry_, entity) && immediate_registry_->valid(entity)) {
                immediate_registry_->destroy(entity);
            }
            return;
        }
        plant_spawns_.push_back(std::move(materialize));
    }

    void queue_creature_spawn(SpawnMaterializer materialize) {
        if (!materialize) {
            return;
        }
        if (immediate_registry_ != nullptr) {
            const entt::entity entity = SimulationWorld::create_entity(*immediate_registry_);
            if (!materialize(*immediate_registry_, entity) && immediate_registry_->valid(entity)) {
                immediate_registry_->destroy(entity);
            }
            return;
        }
        creature_spawns_.push_back(std::move(materialize));
    }

    void apply(entt::registry& registry) {
        for (auto& mutation : registry_mutations_) {
            if (mutation) {
                mutation(registry);
            }
        }
        registry_mutations_.clear();

        std::stable_sort(
            destroy_commands_.begin(),
            destroy_commands_.end(),
            [](const DestroyCommand& lhs, const DestroyCommand& rhs) {
                const auto lhs_id = static_cast<std::uint32_t>(entt::to_integral(lhs.entity));
                const auto rhs_id = static_cast<std::uint32_t>(entt::to_integral(rhs.entity));
                if (lhs_id == rhs_id) {
                    return lhs.order < rhs.order;
                }
                return lhs_id < rhs_id;
            });

        for (auto& destroy : destroy_commands_) {
            if (!registry.valid(destroy.entity)) {
                continue;
            }
            if (destroy.callback) {
                destroy.callback(registry, destroy.entity);
            }
            if (registry.valid(destroy.entity)) {
                registry.destroy(destroy.entity);
            }
        }
        destroy_commands_.clear();

        for (auto& materialize : plant_spawns_) {
            const entt::entity entity = SimulationWorld::create_entity(registry);
            if (!materialize(registry, entity) && registry.valid(entity)) {
                registry.destroy(entity);
            }
        }
        plant_spawns_.clear();

        for (auto& materialize : creature_spawns_) {
            const entt::entity entity = SimulationWorld::create_entity(registry);
            if (!materialize(registry, entity) && registry.valid(entity)) {
                registry.destroy(entity);
            }
        }
        creature_spawns_.clear();
    }

    void clear() {
        registry_mutations_.clear();
        destroy_commands_.clear();
        plant_spawns_.clear();
        creature_spawns_.clear();
        next_order_ = 0;
    }

private:
    struct DestroyCommand {
        entt::entity entity{entt::null};
        DestroyCallback callback{};
        std::uint64_t order{0};
    };

    entt::registry* immediate_registry_{nullptr};
    std::vector<RegistryMutation> registry_mutations_{};
    std::vector<DestroyCommand> destroy_commands_{};
    std::vector<SpawnMaterializer> plant_spawns_{};
    std::vector<SpawnMaterializer> creature_spawns_{};
    std::uint64_t next_order_{0};
};

}  // namespace evolution::sim
