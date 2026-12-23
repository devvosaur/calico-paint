#include "calico/calico_input_actions.h"
#include <godot_cpp/classes/input_map.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <type_traits>

namespace calico
{
using godot::ProjectSettings;

template <typename Function>
void register_action(const StringName& action, Function&& evt_builder)
{
	static_assert(std::is_invocable_v<Function>, "function must return an input event");
	static_assert(std::is_convertible_v<std::invoke_result_t<Function>, Ref<InputEvent>>, "result must be convertible to input event");

	ProjectSettings* ps = ProjectSettings::get_singleton();
	ERR_FAIL_NULL_MSG(ps, "could not retrieve project settings singleton");

	StringName setting_name = vformat("input/%s", action);
	static const StringName deadzone_sname{ "deadzone" };
	static const StringName events_sname{ "events" };

	if (!ps->has_setting(setting_name))
	{
		Ref<InputEvent> evt = evt_builder();
		Dictionary dict{};
		dict.set(deadzone_sname, .5f);
		dict.set(events_sname, Array{ evt });
		ps->set_setting(setting_name, dict);
	}
}
void register_default_actions()
{
	const CalicoInputActions& actions = CalicoInputActions::get_default_actions();

	register_action(
		actions.paint,
		[]() -> Ref<InputEventMouseButton>
		{
			Ref<InputEventMouseButton> evt = memnew(InputEventMouseButton);
			evt->set_button_index(MouseButton::MOUSE_BUTTON_LEFT);
			evt->set_pressed(true);
			evt->set_device(InputEvent::DEVICE_ID_EMULATION);
			return evt;
		}
	);
	
	register_action(
		actions.camera_rot,
		[]() -> Ref<InputEventMouseButton>
		{
			Ref<InputEventMouseButton> evt = memnew(InputEventMouseButton);
			evt->set_button_index(MouseButton::MOUSE_BUTTON_MIDDLE);
			evt->set_pressed(true);
			evt->set_device(InputEvent::DEVICE_ID_EMULATION);
			return evt;
		}
	);
	register_action(
		actions.camera_pan,
		[]() -> Ref<InputEventMouseButton>
		{
			Ref<InputEventMouseButton> evt = memnew(InputEventMouseButton);
			evt->set_button_index(MouseButton::MOUSE_BUTTON_MIDDLE);
			evt->set_pressed(true);
			evt->set_shift_pressed(true);
			evt->set_device(InputEvent::DEVICE_ID_EMULATION);
			return evt;
		}
	);
}

const CalicoInputActions& CalicoInputActions::get_default_actions()
{
	static CalicoInputActions actions{
		.paint = "calico_paint",
		.camera_rot = "calico_rotate_camera",
		.camera_pan = "calico_pan_camera"
	};

	return actions;
}

}

