#ifndef CALICO_CALICO_INPUT_ACTIONS_H
#define CALICO_CALICO_INPUT_ACTIONS_H
#include "calico/godot_types.h"
#include <godot_cpp/variant/string_name.hpp>

namespace calico
{

struct CalicoInputActions
{
	StringName paint;
	StringName camera_rot;
	StringName camera_pan;

	static const CalicoInputActions& get_default_actions();
};

void register_default_actions();

}


#endif // CALICO_CALICO_INPUT_ACTIONS_H
