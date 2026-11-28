#include "evolution/sim_api/product_runtime.h"

namespace evolution::sim_api {

ProductRuntime::ProductRuntime() : runner_(commands_, snapshots_) {
}

ProductRuntime::~ProductRuntime() {
    stop();
}

CommandResult ProductRuntime::start(const SimConfig& config, ProductTimePolicy policy) {
    return runner_.start(config, policy);
}

void ProductRuntime::stop() {
    runner_.stop();
}

void ProductRuntime::set_paused(bool paused) {
    runner_.set_paused(paused);
}

void ProductRuntime::step_one_tick() {
    runner_.request_step();
}

void ProductRuntime::set_time_scale(double scale) noexcept {
    runner_.set_time_scale(scale);
}

double ProductRuntime::time_scale() const noexcept {
    return runner_.time_scale();
}

std::uint64_t ProductRuntime::submit_command(ProductCommand command) {
    return commands_.push(command);
}

bool ProductRuntime::acquire_render_frame(RenderFrameView& out, double presentation_time_s) const {
    return snapshots_.acquire_latest(out, presentation_time_s);
}

RuntimeStats ProductRuntime::stats() const {
    return runner_.stats();
}

void ProductRuntime::set_inspected_entity(StableId id) noexcept {
    runner_.set_inspected_entity(id);
}

StableId ProductRuntime::latest_inspected_entity() const {
    return runner_.latest_inspected_entity();
}

std::optional<EntityInspection> ProductRuntime::latest_entity_inspection() const {
    return runner_.latest_entity_inspection();
}

std::optional<BrainInspection> ProductRuntime::latest_brain_inspection() const {
    return runner_.latest_brain_inspection();
}

}  // namespace evolution::sim_api
