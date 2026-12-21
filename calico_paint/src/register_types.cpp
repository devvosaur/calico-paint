#include <godot_cpp/core/class_db.hpp>
#include <gdextension_interface.h>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>
#include "calico/calico_painter.h"
#include "calico/calico_brush.h"
#include "calico/calico_input_actions.h"
#include "calico/calico_paint_controller.h"

using namespace godot;
using namespace calico;

void initialize_calico_paint_module(ModuleInitializationLevel p_level);
void uninitialize_calico_paint_module(ModuleInitializationLevel p_level);

extern "C"
{

// Initialization.
GDExtensionBool GDE_EXPORT calico_paint_library_init(GDExtensionInterfaceGetProcAddress p_get_proc_address, const GDExtensionClassLibraryPtr p_library, GDExtensionInitialization *r_initialization)
{
	godot::GDExtensionBinding::InitObject init_obj(p_get_proc_address, p_library, r_initialization);
	
	init_obj.register_initializer(initialize_calico_paint_module);
	init_obj.register_terminator(uninitialize_calico_paint_module);
	init_obj.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
	
	return init_obj.init();
}

}

// x macros
#define CALICO_CLASSES(x) \
	x(CalicoPainter) \
	x(CalicoBrush) \
	x(CalicoPaintController)


void initialize_calico_paint_module(ModuleInitializationLevel p_level)
{
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE)
	{
		return;
	}

	CALICO_CLASSES(GDREGISTER_CLASS)

	register_default_actions();
}

void uninitialize_calico_paint_module(ModuleInitializationLevel p_level)
{
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE)
	{
		return;
	}
}
