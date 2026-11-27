#include "evolution/godot_extension/register_types.h"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>

#include "evolution/godot_extension/evolution_sim_node.h"
#include "evolution/godot_extension/creature_plan_mesh.h"
#include "evolution/godot_extension/creature_sdf_baker.h"

using godot::ClassDB;
using godot::GDExtensionBinding;
using godot::ModuleInitializationLevel;

void initialize_evolution_sim_module(ModuleInitializationLevel level) {
    if (level != godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
        return;
    }

    ClassDB::register_class<evolution::godot_extension::EvolutionSimNode>();
    ClassDB::register_class<evolution::godot_extension::CreaturePlanMeshBaker>();
    ClassDB::register_class<evolution::godot_extension::CreatureSdfBaker>();
}

void uninitialize_evolution_sim_module(ModuleInitializationLevel level) {
    if (level != godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
        return;
    }
}

extern "C" {

GDExtensionBool GDE_EXPORT evolution_sim_library_init(
    GDExtensionInterfaceGetProcAddress get_proc_address,
    GDExtensionClassLibraryPtr library,
    GDExtensionInitialization* initialization) {
    GDExtensionBinding::InitObject init_obj(get_proc_address, library, initialization);

    init_obj.register_initializer(initialize_evolution_sim_module);
    init_obj.register_terminator(uninitialize_evolution_sim_module);
    init_obj.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);

    return init_obj.init();
}
}
