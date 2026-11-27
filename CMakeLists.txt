cmake_minimum_required(VERSION 3.20)
project(evolution LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    add_compile_definitions(_USE_MATH_DEFINES)
    set(PROJECT_WARNING_FLAGS /W4 /permissive-)
    set(PROJECT_COMMON_SUPPRESSIONS /wd4100) # unreferenced formal parameter
else()
    set(PROJECT_WARNING_FLAGS -Wall -Wextra -Wpedantic)
    set(PROJECT_COMMON_SUPPRESSIONS -Wno-unused-parameter)
endif()

# Build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

option(EVOLUTION_PRODUCT_FAST_MATH "Enable non-strict product-only fast-math Release optimizations" OFF)
option(EVOLUTION_USE_CCACHE "Use ccache as the compiler launcher when available" OFF)
option(EVOLUTION_UNITY_BUILD "Build project targets as unity translation units" OFF)
option(EVOLUTION_PRECOMPILE_HEADERS "Precompile common C++ and EnTT headers" OFF)
option(EVOLUTION_UNITY_TESTS "Batch sim_tests sources (tests are rarely edited; sim code stays per-file)" OFF)
option(EVOLUTION_BUILD_GODOT_EXTENSION "Build the Godot native extension" ON)

if(EVOLUTION_USE_CCACHE)
    find_program(EVOLUTION_CCACHE_PROGRAM ccache)
    if(EVOLUTION_CCACHE_PROGRAM)
        set(CMAKE_CXX_COMPILER_LAUNCHER "${EVOLUTION_CCACHE_PROGRAM}" CACHE STRING "Compiler launcher" FORCE)
        message(STATUS "Using ccache: ${EVOLUTION_CCACHE_PROGRAM}")
    else()
        message(WARNING "EVOLUTION_USE_CCACHE=ON but ccache was not found; continuing without a launcher")
    endif()
endif()

if(EVOLUTION_UNITY_BUILD)
    set(CMAKE_UNITY_BUILD ON CACHE BOOL "" FORCE)
    set(CMAKE_UNITY_BUILD_BATCH_SIZE 8 CACHE STRING "Unity source files per batch" FORCE)
endif()

# Release optimization. Keep strict floating-point by default for deterministic replay gates.
if(NOT MSVC)
    add_compile_options(
        $<$<CONFIG:Release>:-O3>
        $<$<CONFIG:Release>:-march=native>
        $<$<CONFIG:Release>:-funroll-loops>
    )
    if(EVOLUTION_PRODUCT_FAST_MATH)
        add_compile_options($<$<CONFIG:Release>:-ffast-math>)
    endif()
endif()



# Output directories
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# Include directories
include_directories(${CMAKE_SOURCE_DIR}/sim/include)

# Find or fetch dependencies
include(FetchContent)

set(FLATBUFFERS_BUILD_FLATC ON CACHE BOOL "" FORCE)
set(FLATBUFFERS_BUILD_TESTS OFF CACHE BOOL "" FORCE)

# EnTT (header-only)
FetchContent_Declare(
    entt
    GIT_REPOSITORY https://github.com/skypjack/entt.git
    GIT_TAG v3.12.2
)
FetchContent_MakeAvailable(entt)

# spdlog
FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.13.0
)
FetchContent_MakeAvailable(spdlog)

# GoogleTest
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.14.0
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

# nlohmann/json (header-only)
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
)
FetchContent_MakeAvailable(nlohmann_json)

if(EVOLUTION_BUILD_GODOT_EXTENSION)
    # Godot C++ bindings for the product frontend GDExtension.
    FetchContent_Declare(
        godot_cpp
        GIT_REPOSITORY https://github.com/godotengine/godot-cpp.git
        GIT_TAG godot-4.2.2-stable
    )
    FetchContent_MakeAvailable(godot_cpp)
endif()

# FlatBuffers (for future genome serialization)
FetchContent_Declare(
    flatbuffers
    GIT_REPOSITORY https://github.com/google/flatbuffers.git
    GIT_TAG v24.3.25
)
FetchContent_MakeAvailable(flatbuffers)

# FlatBuffers' generator sources contain same-named internal symbols across
# language backends; unity-compiling flatc merges those translation units and
# causes redefinitions. Keep unity enabled for project targets only.
if(TARGET flatc)
    set_target_properties(flatc PROPERTIES UNITY_BUILD OFF)
elseif(TARGET flatbuffers::flatc)
    set_target_properties(flatbuffers::flatc PROPERTIES UNITY_BUILD OFF)
endif()

if(WIN32)
    # Keep the Windows viewer build self-contained; SQLite is not part of the
    # MSVC SDK and is otherwise unavailable to a clean developer machine.
    FetchContent_Declare(
        sqlite3
        URL https://www.sqlite.org/2024/sqlite-amalgamation-3450300.zip
    )
    FetchContent_MakeAvailable(sqlite3)
    add_library(sqlite3_static STATIC ${sqlite3_SOURCE_DIR}/sqlite3.c)
    target_include_directories(sqlite3_static PUBLIC ${sqlite3_SOURCE_DIR})
    add_library(SQLite::SQLite3 ALIAS sqlite3_static)
else()
    find_package(SQLite3 REQUIRED)
endif()

if(TARGET flatbuffers::flatc)
    set(FLATBUFFERS_FLATC_EXECUTABLE $<TARGET_FILE:flatbuffers::flatc>)
elseif(EXISTS "${CMAKE_BINARY_DIR}/bin/flatc")
    set(FLATBUFFERS_FLATC_EXECUTABLE "${CMAKE_BINARY_DIR}/bin/flatc")
else()
    set(FLATBUFFERS_FLATC_EXECUTABLE "flatc")
endif()

# FlatBuffers genome schema code generation
set(GENOME_SCHEMA ${CMAKE_SOURCE_DIR}/proto/genome.fbs)
set(GENOME_GENERATED_DIR ${CMAKE_BINARY_DIR}/generated/genome)
set(GENOME_GENERATED_HEADER ${GENOME_GENERATED_DIR}/genome_generated.h)

add_custom_command(
    OUTPUT ${GENOME_GENERATED_HEADER}
    COMMAND ${FLATBUFFERS_FLATC_EXECUTABLE}
            --cpp
            --gen-object-api
            --scoped-enums
            -o ${GENOME_GENERATED_DIR}
            ${GENOME_SCHEMA}
    DEPENDS ${GENOME_SCHEMA}
    COMMENT "Generating FlatBuffers code for genome schema"
    VERBATIM
)

add_custom_target(genome_schema_codegen ALL
    DEPENDS ${GENOME_GENERATED_HEADER}
)

add_library(genome_schema INTERFACE)
add_dependencies(genome_schema genome_schema_codegen)
target_include_directories(genome_schema INTERFACE ${GENOME_GENERATED_DIR})

add_library(sim_genetics
    sim/src/genetics/rng.cpp
    sim/src/genetics/genome_storage.cpp
    sim/src/genetics/founder_genomes.cpp
    sim/src/genetics/derived_traits.cpp
    sim/src/genetics/phenotype_builder.cpp
    sim/src/genetics/genome_ops.cpp
    sim/src/genetics/body_plan.cpp
    sim/src/genetics/brain_affinity.cpp
    sim/src/genetics/trait_extraction.cpp
)

target_include_directories(sim_genetics PUBLIC
    ${CMAKE_SOURCE_DIR}/sim/include
)

target_link_libraries(sim_genetics PUBLIC
    genome_schema
    flatbuffers
    EnTT::EnTT
    spdlog::spdlog
)

target_compile_options(sim_genetics PRIVATE
    ${PROJECT_WARNING_FLAGS}
)
add_dependencies(sim_genetics genome_schema_codegen)

# Modular simulation libraries
add_library(sim_runtime
    sim/src/state_digest.cpp
    sim/src/energy_economy.cpp
    sim/src/job_system.cpp
    sim/src/scheduler.cpp
    sim/src/simulation_app.cpp
    sim/src/simulation_world.cpp
    sim/src/hot/creature_frame_table.cpp
    sim/src/hot/plant_frame_table.cpp
    sim/src/lineage_registry.cpp
)

add_library(sim_environment
    sim/src/environment/state_digest.cpp
    sim/src/environment/environment.cpp
    sim/src/environment/environment_bootstrap.cpp
    sim/src/environment/soil_system.cpp
    sim/src/environment/soil_volume.cpp
    sim/src/environment/ecological_memory.cpp
    sim/src/environment/patch_ecology.cpp
    sim/src/environment/plant_genetics.cpp
    sim/src/environment/plant_systems.cpp
    sim/src/environment/water_ecology_system.cpp
    sim/src/environment/creature_spatial_index.cpp
    sim/src/environment/feeding_system.cpp
    sim/src/diagnostics/feeding_diagnostics.cpp
    sim/src/diagnostics/plant_diagnostics.cpp
)

add_library(sim_physics
    sim/src/physics_system.cpp
    sim/src/physics/broad_phase.cpp
    sim/src/physics/narrow_phase.cpp
    sim/src/physics/simple_backend.cpp
    sim/src/physics/state_digest.cpp
)

add_library(sim_telemetry
    sim/src/stats_system.cpp
    sim/src/telemetry/telemetry_system.cpp
    sim/src/telemetry/telemetry_schema.cpp
    sim/src/telemetry/telemetry_config.cpp
    sim/src/telemetry/telemetry_entity_snapshots.cpp
)

add_library(sim_ecology
    sim/src/disease_system.cpp
    sim/src/scent_system.cpp
    sim/src/scent_sensing.cpp
    sim/src/carcass_system.cpp
    sim/src/environment/scent_field.cpp
    sim/src/environment/compaction_grid.cpp
    sim/src/game_trail_system.cpp
    sim/src/environment/flora_v2.cpp
    sim/src/environment/flora_v2_system.cpp
    sim/src/environment/flora_v3.cpp
    sim/src/environment/canopy_gi.cpp
    sim/src/environment/flora_v3_system.cpp
    sim/src/energy_accounting_system.cpp
    sim/src/digestion_system.cpp
    sim/src/creature_death_settlement.cpp
    sim/src/derived_state_refresh_system.cpp
    sim/src/lifecycle_update_system.cpp
    sim/src/metabolism_system.cpp
    sim/src/brain_inference_system.cpp
    sim/src/brain/affinity_brain_step.cpp
    sim/src/brain_inference_runtime.cpp
    sim/src/perception/raw_optics.cpp
    sim/src/perception/raw_optics_geometry.cpp
    sim/src/perception/vision_system.cpp
    sim/src/motor_system.cpp
    sim/src/biomechanics_v2.cpp
    sim/src/biomechanics_runtime.cpp
    sim/src/system_state_digest.cpp
    sim/src/maturity_tracking_system.cpp
    sim/src/population_monitor.cpp
    sim/src/species_index_system.cpp
    sim/src/reproduction_system.cpp
    sim/src/diagnostics/reproduction_diagnostics.cpp
    sim/src/scenario.cpp
    sim/src/scenario_registry.cpp
    sim/src/scenario_resolution.cpp
)

add_library(sim_api
    sim/src/sim_api/evolution_sim.cpp
    sim/src/sim_api/command_queue.cpp
    sim/src/sim_api/product_runtime.cpp
    sim/src/sim_api/simulation_runner.cpp
    sim/src/sim_api/snapshot_hash.cpp
    sim/src/sim_api/snapshot_ring_buffer.cpp
)

# Compatibility aggregation target
add_library(sim_core INTERFACE)

target_include_directories(sim_runtime PUBLIC ${CMAKE_SOURCE_DIR}/sim/include)
target_include_directories(sim_environment PUBLIC ${CMAKE_SOURCE_DIR}/sim/include)
target_include_directories(sim_physics PUBLIC ${CMAKE_SOURCE_DIR}/sim/include)
target_include_directories(sim_telemetry PUBLIC ${CMAKE_SOURCE_DIR}/sim/include)
target_include_directories(sim_ecology PUBLIC ${CMAKE_SOURCE_DIR}/sim/include)

target_link_libraries(sim_runtime PUBLIC
    EnTT::EnTT
    spdlog::spdlog
)

target_link_libraries(sim_environment PUBLIC
    sim_runtime
    EnTT::EnTT
    spdlog::spdlog
    genome_schema
    flatbuffers
)

target_link_libraries(sim_physics PUBLIC
    sim_runtime
    EnTT::EnTT
    spdlog::spdlog
)

target_link_libraries(sim_telemetry PUBLIC
    sim_runtime
    sim_environment
    sim_genetics
    EnTT::EnTT
    spdlog::spdlog
    nlohmann_json::nlohmann_json
    SQLite::SQLite3
)

target_link_libraries(sim_ecology PUBLIC
    sim_runtime
    sim_environment
    sim_physics
    sim_telemetry
    sim_genetics
    EnTT::EnTT
    spdlog::spdlog
)

target_link_libraries(sim_core INTERFACE
    sim_runtime
    sim_environment
    sim_physics
    sim_telemetry
    sim_ecology
)

target_include_directories(sim_api PUBLIC
    ${CMAKE_SOURCE_DIR}/sim/include
)

target_link_libraries(sim_api PUBLIC
    sim_core
)

# Stable, widely used headers only (std, EnTT, spdlog): a project header here would make
# every edit to it rebuild whole targets. dev-fast enables this; release does not.
set(EVOLUTION_PCH_HEADERS
    <algorithm> <array> <atomic> <chrono> <cmath> <cstddef> <cstdint> <functional> <limits>
    <map> <memory> <mutex> <numeric> <optional> <random> <span> <stdexcept> <string>
    <string_view> <unordered_map> <unordered_set> <utility> <vector>
    <entt/entt.hpp> <spdlog/spdlog.h>)
if(EVOLUTION_PRECOMPILE_HEADERS)
    foreach(_evolution_target IN ITEMS sim_genetics sim_runtime sim_environment sim_physics
                                      sim_telemetry sim_ecology sim_api)
        target_precompile_headers(${_evolution_target} PRIVATE ${EVOLUTION_PCH_HEADERS})
    endforeach()
endif()

if(WIN32)
    set(EVOLUTION_GDEXTENSION_PLATFORM windows)
elseif(APPLE)
    set(EVOLUTION_GDEXTENSION_PLATFORM macos)
else()
    set(EVOLUTION_GDEXTENSION_PLATFORM linux)
endif()

if(EVOLUTION_BUILD_GODOT_EXTENSION)
add_library(evolution_sim_gdextension SHARED
    game/native/evolution_sim/src/creature_sdf_baker.cpp
    game/native/evolution_sim/src/evolution_sim_node.cpp
    game/native/evolution_sim/src/flora_diorama_packer.cpp
    game/native/evolution_sim/src/register_types.cpp
)

target_include_directories(evolution_sim_gdextension PRIVATE
    ${CMAKE_SOURCE_DIR}/game/native/evolution_sim/include
)

target_link_libraries(evolution_sim_gdextension PRIVATE
    sim_api
    sim_core
    godot-cpp
)

set_target_properties(evolution_sim_gdextension PROPERTIES
    OUTPUT_NAME "evolution_sim.${EVOLUTION_GDEXTENSION_PLATFORM}.$<IF:$<CONFIG:Debug>,template_debug,template_release>.x86_64"
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/game/addons/evolution_sim
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/game/addons/evolution_sim
)
endif()

# Main executable
add_executable(sim_app
    sim/src/main.cpp
)

target_link_libraries(sim_app PRIVATE
    sim_core
)

add_executable(plant_community_probe tools/ecology/plant_community_probe.cpp)
target_link_libraries(plant_community_probe PRIVATE sim_core)

add_executable(predation_arena tools/ecology/predation_arena.cpp)
target_link_libraries(predation_arena PRIVATE sim_core)
add_executable(forage_arena tools/ecology/forage_arena.cpp)
target_link_libraries(forage_arena PRIVATE sim_core)
add_executable(brain_evolvability_arena tools/ecology/brain_evolvability_arena.cpp)
target_link_libraries(brain_evolvability_arena PRIVATE sim_core)

add_executable(genome_census tools/ecology/genome_census.cpp)
target_link_libraries(genome_census PRIVATE sim_core)

add_executable(niche_survey tools/ecology/niche_survey.cpp)
target_link_libraries(niche_survey PRIVATE sim_core)

add_executable(morphology_evolution tools/ecology/morphology_evolution.cpp)
target_link_libraries(morphology_evolution PRIVATE sim_core)

# Compiler warnings
target_compile_options(sim_runtime PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}  # Common in callback-heavy code
)
target_compile_options(sim_environment PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}  # Common in callback-heavy code
)
target_compile_options(sim_physics PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}  # Common in callback-heavy code
)
target_compile_options(sim_telemetry PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}  # Common in callback-heavy code
)
target_compile_options(sim_ecology PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}  # Common in callback-heavy code
)
target_compile_options(sim_api PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}
)
if(EVOLUTION_BUILD_GODOT_EXTENSION)
    target_compile_options(evolution_sim_gdextension PRIVATE
        ${PROJECT_WARNING_FLAGS}
        ${PROJECT_COMMON_SUPPRESSIONS}
    )
endif()

target_compile_options(sim_app PRIVATE
    ${PROJECT_WARNING_FLAGS}
)

# Debug symbols even in Release
set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -g")

enable_testing()

if(UNIX)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME ParallelSimulationRegression
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/perf/check_parallel_regression.py
                --binary $<TARGET_FILE:sim_app>)
        set_tests_properties(ParallelSimulationRegression PROPERTIES
            LABELS "integration;concurrency" TIMEOUT 2500 RUN_SERIAL TRUE
            SKIP_RETURN_CODE 77)
    endif()
endif()

add_executable(sim_tests
    tests/sim/test_disease.cpp
    tests/sim/test_scent.cpp
    tests/sim/test_scent_plumes_signals.cpp
    tests/sim/test_disease_sir.cpp
    tests/physics/test_narrow_phase.cpp
    tests/physics/test_simple_backend.cpp
    tests/genetics/test_brain_affinity.cpp
    tests/genetics/test_founder_eat_modulation.cpp
    tests/genetics/test_genome_storage.cpp
    tests/genetics/test_trait_extraction.cpp
    tests/genetics/test_compatibility_distance.cpp
    tests/genetics/test_mutation_crossover.cpp
    tests/sim/test_plant_evolution.cpp
    tests/genetics/test_body_plan.cpp
    tests/sim/test_maturity_tracking.cpp
    tests/sim/test_job_system.cpp
    tests/sim/test_scheduler_stages.cpp
    tests/sim/test_runtime_contracts.cpp
    tests/sim/test_fixtures.cpp
    tests/sim/test_rng_seed_derivation.cpp
    tests/sim/test_species_clustering.cpp
    tests/sim/test_biome_water_determinism.cpp
    tests/sim/test_water_ecology.cpp
    tests/sim/test_locomotion_system.cpp
    tests/sim/test_plant_species_mapping.cpp
    tests/sim/test_reproduction_determinism.cpp
    tests/sim/test_offspring_first_feed.cpp
    tests/sim/test_integration_system_ordering.cpp
    tests/sim/test_telemetry.cpp
    tests/sim/test_state_digest.cpp
    tests/sim/test_performance_cadence.cpp
    tests/sim/test_ecological_memory.cpp
    tests/sim/test_scenarios.cpp
    tests/sim/test_scenario_resolution.cpp
    tests/sim/test_ecs_lifecycle.cpp
    tests/sim/test_energy_economy.cpp
    tests/sim/test_plant_community.cpp
    tests/sim/test_consumer_energy_microcosms.cpp
    tests/sim/test_integration_invariants.cpp
    tests/sim/test_creature_spatial_index.cpp
    tests/sim/test_plant_spatial_index.cpp
    tests/sim/test_vision_system.cpp
    tests/sim/test_raw_optics.cpp
    tests/sim/test_biomechanics_v2.cpp
    tests/sim/test_action_observation.cpp
    tests/sim/test_contact_sense.cpp
    tests/sim/test_physics_world_bounds.cpp
    tests/sim/test_advanced_predation.cpp
    tests/sim/test_population_monitor.cpp
    tests/sim/test_density_reproduction.cpp
    tests/sim/test_population_dynamics_e2e.cpp
    tests/sim/test_environment_bootstrap_regression.cpp
    tests/sim/test_scenario_bootstrap_feeding.cpp
    tests/sim/test_scaling_controls.cpp
    tests/sim/test_sim_api.cpp
    tests/sim/ecology/test_patch_ecology.cpp
    tests/sim/ecology/test_niche_ecology.cpp
    tests/sim/test_game_trails.cpp
    tests/sim/test_flora_v2.cpp
    tests/sim/test_v2_bridge.cpp
    tests/sim/test_flora_v3.cpp
    tests/sim/test_canonical_stack.cpp
)

if(EVOLUTION_PRECOMPILE_HEADERS)
    target_precompile_headers(sim_tests PRIVATE ${EVOLUTION_PCH_HEADERS} <gtest/gtest.h>)
endif()

if(EVOLUTION_UNITY_TESTS)
    set_target_properties(sim_tests PROPERTIES UNITY_BUILD ON UNITY_BUILD_BATCH_SIZE 8)
endif()

# Files whose file-local helpers share names with a batch neighbour; compiled on their own.
set_source_files_properties(
    sim/src/motor_system.cpp sim/src/sim_api/snapshot_hash.cpp
    sim/src/genetics/trait_extraction.cpp tests/sim/test_density_reproduction.cpp
    PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)

target_link_libraries(sim_tests PRIVATE
    sim_core
    sim_api
    GTest::gtest_main
)

target_compile_options(sim_tests PRIVATE ${PROJECT_WARNING_FLAGS})

include(GoogleTest)
gtest_discover_tests(sim_tests)

# Test categories for local development workflows
# Use ctest -R <pattern> to run specific test groups
#
# Smoke tests (fast sanity checks):
#   ctest --test-dir build -R "Mutation.Determinism|Crossover.Determinism|RngSeedDerivation.DeterministicSameInputs|IntegrationSystemOrdering.DeterministicRun" --output-on-failure
#
# Determinism tests:
#   ctest --test-dir build -R "Determinism|RngSeedDerivation|SpeciesClustering.(DeterministicSameGenomes|ReproducibleAcrossRuns)|BiomeMap.DeterministicSameSeed|WaterMap.DeterministicSameSeed" --output-on-failure
#
# Integration tests (cross-system):
#   ctest --test-dir build -R "IntegrationSystemOrdering|BiomeWaterIntegration|PlantSpeciesMapping" --output-on-failure
#
# Performance tests:
#   ctest --test-dir build -R "PerformanceCadence" --output-on-failure
#
# Run all tests:
#   ctest --test-dir build --output-on-failure

add_executable(parasite_microcosm tools/ecology/parasite_microcosm.cpp)


add_executable(parasite_benchmark tools/ecology/parasite_benchmark.cpp)


# These standalone disease probes enter the existing static-library cycle through
# ecology rather than scenario setup. GNU linkers require a rescan of that group.
foreach(parasite_probe parasite_microcosm parasite_benchmark)
    if(MSVC OR APPLE)
        target_link_libraries(${parasite_probe} PRIVATE sim_core)
    else()
        target_link_libraries(${parasite_probe} PRIVATE
            "-Wl,--start-group" sim_runtime sim_environment sim_physics
            sim_telemetry sim_ecology sim_genetics "-Wl,--end-group")
    endif()
endforeach()
