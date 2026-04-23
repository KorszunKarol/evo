#include <cstdlib>
#include <cstdio>
#include "render2/render_app.h"
#include "render2/sim_bridge.h"
#include "evolution/sim/simulation_app.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/simulation_world.h"

int main() {
    // ─── Simulation ownership ───────────────────────────────────────────────
    evolution::sim::SimulationApp sim;
    evolution::genetics::GenomeStorage storage;
    evolution::sim::SimulationScenario scenario{};
    scenario.environment.terrain.width_cells = 144;
    scenario.environment.terrain.height_cells = 144;
    scenario.environment.terrain.cell_size = 1.5f;
    scenario.environment.terrain.elevation_scale = 24.0f;
    scenario.environment.terrain.seed = 2025;
    scenario.environment.plants.initial_count = 1000;
    scenario.initial_population = 180;
    scenario.telemetry.enabled = false;
    scenario.telemetry.profile = evolution::sim::TelemetryProfile::Off;
    scenario.population.hard_cap = 1800;
    scenario.population.target_cap = 1300;
    
    evolution::sim::setup_scenario(sim, storage, scenario);
    
    // ─── Renderer setup ─────────────────────────────────────────────────────
    evo::render::RenderApp render;
    if (!render.init()) return EXIT_FAILURE;
    if (!render.initRenderers()) return EXIT_FAILURE;
    
    // Position camera over terrain center
    const auto* terrain = sim.world().terrain();
    if (terrain) {
        float cx = terrain->width() * terrain->cell_size() * 0.5f;
        float cz = terrain->height_cells() * terrain->cell_size() * 0.5f;
        render.camera().target = glm::vec3(cx, 5.0f, cz);
    }
    
    // ─── Main loop ──────────────────────────────────────────────────────────
    float accumulator = 0.0f;
    
    while (true) {
        float dt = 0.0f;
        if (!render.beginFrame(dt)) break;
        
        // Simulation tick
        float simDt = static_cast<float>(sim.fixed_dt());
        if (!render.paused()) {
            accumulator += dt * render.simSpeed();
            int steps = 0;
            while (accumulator >= simDt && steps < 3) {
                sim.tick();
                accumulator -= simDt;
                steps++;
            }
        } else if (render.stepOnce()) {
            sim.tick();
            render.clearStepOnce();
        }
        
        // Extract & render
        auto snapshot = evo::render::extractScene(sim);
        render.renderSnapshot(snapshot);
        
        render.endFrame();
    }
    
    return EXIT_SUCCESS;
}
