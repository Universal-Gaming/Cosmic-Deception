#include "cosmic_game_register.h"

#include "cosmic_runtime.h"
#include "cosmic_tasks.h"
#include "cosmic_world.h"

#include "core/config/engine.h"
#include "core/object/class_registry.h"
#include "scene/stage/stage.h"
#include "scene/stage/window.h"

namespace {
bool attached = false;
void attach_cosmic() {
	Stage *stage = Stage::get_singleton();
	if (attached || !stage || !stage->get_current_scene() || Engine::get_singleton()->is_editor_hint() || !stage->get_current_scene()->has_meta("cosmic_game")) {
		return;
	}
	attached = true;
	auto *runtime = memnew(CosmicRuntime);
	runtime->set_name("CosmicRuntime");
	stage->get_root()->add_child(runtime);
}
} //namespace

void initialize_cosmic_game_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		ORBLIT_REGISTER_CLASS(CosmicRuntime);
		ORBLIT_REGISTER_CLASS(CosmicWorld);
		ORBLIT_REGISTER_CLASS(CosmicTasks);
		Stage::add_idle_callback(attach_cosmic);
	}
}
void uninitialize_cosmic_game_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		attached = false;
	}
}
