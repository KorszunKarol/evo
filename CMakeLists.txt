cmake_minimum_required(VERSION 3.20)
project(evolution LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    set(PROJECT_WARNING_FLAGS /W4 /permissive-)
    set(PROJECT_COMMON_SUPPRESSIONS /wd4100) # unreferenced formal parameter
    set(PROJECT_RENDER_SUPPRESSIONS "")
else()
    set(PROJECT_WARNING_FLAGS -Wall -Wextra -Wpedantic)
    set(PROJECT_COMMON_SUPPRESSIONS -Wno-unused-parameter)
    set(PROJECT_RENDER_SUPPRESSIONS -Wno-volatile)
endif()

# Build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Aggressive optimization for Release builds
if(NOT MSVC)
    add_compile_options(
        $<$<CONFIG:Release>:-O3>
        $<$<CONFIG:Release>:-march=native>
        $<$<CONFIG:Release>:-ffast-math>
        $<$<CONFIG:Release>:-funroll-loops>
    )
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

# GLFW
if(UNIX AND NOT APPLE)
    set(GLFW_USE_WAYLAND OFF CACHE BOOL "" FORCE)
endif()
FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.3.8
)
FetchContent_MakeAvailable(glfw)

# GLM (header-only)
FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 0.9.9.8
)
FetchContent_MakeAvailable(glm)

# nlohmann/json (header-only)
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
)
FetchContent_MakeAvailable(nlohmann_json)

# tinygltf (header-only glTF loader)
FetchContent_Declare(
    tinygltf
    GIT_REPOSITORY https://github.com/syoyo/tinygltf.git
    GIT_TAG v2.9.5
)
FetchContent_MakeAvailable(tinygltf)

# OpenGL loader (offline-friendly): use GLFW bundled glad sources.
add_library(glad STATIC
    ${glfw_SOURCE_DIR}/deps/glad_gl.c
)
set_source_files_properties(${glfw_SOURCE_DIR}/deps/glad_gl.c PROPERTIES LANGUAGE CXX)
target_include_directories(glad PUBLIC
    ${glfw_SOURCE_DIR}/deps
)

# Dear ImGui
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.90.2
)
FetchContent_GetProperties(imgui)
if(NOT imgui_POPULATED)
    FetchContent_Populate(imgui)
endif()
set(IMGUI_SOURCE_DIR ${imgui_SOURCE_DIR})
add_library(imgui STATIC
    ${IMGUI_SOURCE_DIR}/imgui.cpp
    ${IMGUI_SOURCE_DIR}/imgui_demo.cpp
    ${IMGUI_SOURCE_DIR}/imgui_draw.cpp
    ${IMGUI_SOURCE_DIR}/imgui_tables.cpp
    ${IMGUI_SOURCE_DIR}/imgui_widgets.cpp
    ${IMGUI_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${IMGUI_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)
target_include_directories(imgui PUBLIC
    ${IMGUI_SOURCE_DIR}
    ${IMGUI_SOURCE_DIR}/backends
    ${CMAKE_SOURCE_DIR}/client/include
)
target_link_libraries(imgui PUBLIC glfw glad)
target_compile_definitions(imgui PUBLIC IMGUI_IMPL_OPENGL_LOADER_GLAD=1)

# FlatBuffers (for future genome serialization)
FetchContent_Declare(
    flatbuffers
    GIT_REPOSITORY https://github.com/google/flatbuffers.git
    GIT_TAG v24.3.25
)
FetchContent_MakeAvailable(flatbuffers)

find_package(SQLite3 REQUIRED)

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
    sim/src/genetics/derived_traits.cpp
    sim/src/genetics/phenotype_builder.cpp
    sim/src/genetics/genome_ops.cpp
    sim/src/genetics/brain_mlp.cpp
    sim/src/genetics/brain_neat.cpp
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
    sim/src/scheduler.cpp
    sim/src/simulation_app.cpp
    sim/src/simulation_world.cpp
)

add_library(sim_environment
    sim/src/environment/environment.cpp
    sim/src/environment/environment_bootstrap.cpp
    sim/src/environment/soil_system.cpp
    sim/src/environment/soil_volume.cpp
    sim/src/environment/plant_systems.cpp
    sim/src/environment/creature_spatial_index.cpp
    sim/src/environment/feeding_system.cpp
)

add_library(sim_physics
    sim/src/physics_system.cpp
    sim/src/physics/broad_phase.cpp
    sim/src/physics/narrow_phase.cpp
    sim/src/physics/solver.cpp
    sim/src/physics/simple_backend.cpp
)

add_library(sim_telemetry
    sim/src/stats_system.cpp
    sim/src/telemetry/telemetry_system.cpp
)

add_library(sim_ecology
    sim/src/derived_state_refresh_system.cpp
    sim/src/lifecycle_update_system.cpp
    sim/src/metabolism_system.cpp
    sim/src/brain_inference_system.cpp
    sim/src/adaptive_control_system.cpp
    sim/src/perception/vision_system.cpp
    sim/src/motor_system.cpp
    sim/src/fitness_update_system.cpp
    sim/src/population_monitor.cpp
    sim/src/species_index_system.cpp
    sim/src/reproduction_system.cpp
    sim/src/scenario.cpp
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

# Main executable
add_executable(sim_app
    sim/src/main.cpp
)

target_link_libraries(sim_app PRIVATE
    sim_core
)

add_executable(brain_audit
    tools/brain_audit.cpp
)
target_link_libraries(brain_audit PRIVATE
    sim_core
)
target_compile_options(brain_audit PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}
)

add_executable(blend_experiment
    tools/blend_experiment.cpp
)
target_link_libraries(blend_experiment PRIVATE
    sim_core
)
target_compile_options(blend_experiment PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}
)

add_executable(phase1_benchmark
    tools/phase1_benchmark.cpp
)
target_link_libraries(phase1_benchmark PRIVATE
    sim_core
)
target_compile_options(phase1_benchmark PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}
)

add_executable(final_benchmark
    tools/final_benchmark.cpp
)
target_link_libraries(final_benchmark PRIVATE
    sim_core
)
target_compile_options(final_benchmark PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}
)

add_executable(profile_systems
    tools/profile_systems.cpp
)
target_link_libraries(profile_systems PRIVATE
    sim_core
)
target_compile_options(profile_systems PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}
)

add_executable(profile_frame
    tools/profile_frame.cpp
)
target_link_libraries(profile_frame PRIVATE
    sim_core
)
target_compile_options(profile_frame PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}
)

add_executable(viability_sweep
    tools/viability_sweep.cpp
)
target_link_libraries(viability_sweep PRIVATE
    sim_core
)
target_compile_options(viability_sweep PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}
)

add_executable(repro_diagnostic
    tools/repro_diagnostic.cpp
)
target_link_libraries(repro_diagnostic PRIVATE
    sim_core
)
target_compile_options(repro_diagnostic PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}
)

add_executable(lifecycle_diagnostic
    tools/lifecycle_diagnostic.cpp
)
target_link_libraries(lifecycle_diagnostic PRIVATE
    sim_core
)
target_compile_options(lifecycle_diagnostic PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}
)

add_executable(frontier_validator
    tools/frontier_validator.cpp
)
target_link_libraries(frontier_validator PRIVATE
    sim_core
)
target_compile_options(frontier_validator PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}
)

add_executable(dense_search
    tools/dense_search.cpp
)
target_link_libraries(dense_search PRIVATE
    sim_core
)
target_compile_options(dense_search PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_COMMON_SUPPRESSIONS}
)

add_executable(render_client
    client/src/main.cpp
    client/src/render2/gfx_core.cpp
    client/src/render2/camera.cpp
    client/src/render2/world_renderer.cpp
    client/src/render2/sim_bridge.cpp
    client/src/render2/render_app.cpp
)

target_link_libraries(render_client PRIVATE
    sim_core
    glfw
    glad
    imgui
    glm::glm
    nlohmann_json::nlohmann_json
)
target_include_directories(render_client PRIVATE
    ${CMAKE_SOURCE_DIR}/client/src
    ${tinygltf_SOURCE_DIR}
)

target_compile_options(render_client PRIVATE
    ${PROJECT_WARNING_FLAGS}
    ${PROJECT_RENDER_SUPPRESSIONS}
)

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

target_compile_options(sim_app PRIVATE
    ${PROJECT_WARNING_FLAGS}
)

# Debug symbols even in Release
set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -g")

enable_testing()

add_executable(sim_tests
    tests/physics/test_narrow_phase.cpp
    tests/physics/test_simple_backend.cpp
    tests/genetics/test_brain_mlp.cpp
    tests/genetics/test_trait_extraction.cpp
    tests/genetics/test_compatibility_distance.cpp
    tests/genetics/test_mutation_crossover.cpp
    tests/sim/test_fitness_update.cpp
    tests/sim/test_scheduler_stages.cpp
    tests/sim/test_runtime_contracts.cpp
    tests/sim/test_fixtures.cpp
    tests/sim/test_rng_seed_derivation.cpp
    tests/sim/test_fitness_component.cpp
    tests/sim/test_species_clustering.cpp
    tests/sim/test_biome_water_determinism.cpp
    tests/sim/test_plant_species_mapping.cpp
    tests/sim/test_reproduction_determinism.cpp
    tests/sim/test_integration_system_ordering.cpp
    tests/sim/test_telemetry.cpp
    tests/sim/test_performance_cadence.cpp
    tests/sim/test_scenarios.cpp
    tests/sim/test_ecs_lifecycle.cpp
    tests/sim/test_integration_invariants.cpp
    tests/sim/test_creature_spatial_index.cpp
    tests/sim/test_plant_spatial_index.cpp
    tests/sim/test_vision_system.cpp
    tests/sim/test_contact_sense.cpp
    tests/sim/test_physics_world_bounds.cpp
    tests/sim/test_advanced_predation.cpp
    tests/sim/test_population_monitor.cpp
    tests/sim/test_density_reproduction.cpp
    tests/sim/test_population_safety.cpp
    tests/sim/test_population_dynamics_e2e.cpp
    tests/sim/test_environment_bootstrap_regression.cpp
    tests/sim/test_scenario_bootstrap_feeding.cpp
    tests/sim/test_scaling_controls.cpp
    tests/sim/test_adaptive_control.cpp
)

target_link_libraries(sim_tests PRIVATE
    sim_core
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
