#include "calico/calico_paint_controller.h"
#include "calico/calico_input_actions.h"
#include "calico/calico_painter.h"
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
using namespace godot;

namespace calico
{
CalicoPaintController::CalicoPaintController()
{
	stroke_builder.setup(1, 0.f);
}
CalicoPaintController::~CalicoPaintController()
{
}
void CalicoPaintController::_ready()
{
	paint_session = memnew(CalicoPainter);
	if (active_mesh.is_valid())
	{
		paint_session->set_mesh(active_mesh, 0);
	}
	else
	{
		set_mesh(default_mesh);
	}

}

void CalicoPaintController::_process(double delta)
{
	// flush any pending strokes
	update_paint_session();
}

void CalicoPaintController::_exit_tree()
{
	paint_session = nullptr;
	active_mesh = nullptr;
	input_mode = INPUT_MODE_NONE;
}

void CalicoPaintController::_unhandled_input(const Ref<InputEvent>& p_event)
{
	const CalicoInputActions& actions = CalicoInputActions::get_default_actions();
	if (input_mode == INPUT_MODE_PAINT)
	{
		if (p_event->is_action_released(actions.paint))
		{
			request_commit();
			input_mode = INPUT_MODE_NONE;
			Input::get_singleton()->set_use_accumulated_input(true); // no longer painting: return to accumulated inputs
		}
		
		Ref<InputEventMouseMotion> mm_evt = p_event;
		if (mm_evt.is_valid())
		{
			stroke_builder.add_sample(mm_evt->get_position(), mm_evt->get_tilt(), mm_evt->get_pressure());
		}
		return;
	}

	if (p_event->is_action_pressed(actions.paint))
	{
		input_mode = INPUT_MODE_PAINT;
		Input::get_singleton()->set_use_accumulated_input(false); // read raw input from mouse/pen when painting
	}
}

void CalicoPaintController::set_mesh(Ref<ArrayMesh> i_mesh)
{
	if (i_mesh == active_mesh)
	{
		// nothing to do
		return;
	}
	active_mesh = nullptr;
	ERR_FAIL_COND(!CalicoPainter::is_mesh_compatible(i_mesh, 0)); 
	active_mesh = i_mesh;
	if (paint_session.is_valid())
	{
		paint_session->cancel();
		paint_session->set_mesh(active_mesh);
	}

}

void CalicoPaintController::set_default_mesh(Ref<ArrayMesh> i_mesh)
{
	default_mesh = nullptr;
	if (CalicoPainter::is_mesh_compatible(i_mesh, 0))
	{
		default_mesh = i_mesh;
	}
}



void CalicoPaintController::update_paint_session(bool commit /*= false*/)
{
	if (stroke_builder.has_pending_strokes())
	{
		stroke_builder.drain_strokes(stroke_buffer);
		paint_session->push_strokes(stroke_buffer);
		paint_session->flush();
		stroke_buffer.clear();
	}

	if (commit)
	{
		paint_session->commit();
	}
}

void CalicoPaintController::request_commit()
{
	stroke_builder.finish_stroke();
	update_paint_session(/*commit=*/true);
	stroke_builder.clear(); // we are done with this sequence. Throw it away
}

void CalicoPaintController::_bind_methods()
{
	ClassDB::bind_method(D_METHOD("set_default_mesh", "i_mesh"), &CalicoPaintController::set_default_mesh);
	ClassDB::bind_method(D_METHOD("get_default_mesh"), &CalicoPaintController::get_default_mesh);
	ClassDB::bind_method(D_METHOD("set_mesh", "i_mesh"), &CalicoPaintController::set_mesh);

	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "default_mesh", PROPERTY_HINT_RESOURCE_TYPE, ArrayMesh::get_class_static(), PROPERTY_USAGE_DEFAULT), "set_default_mesh", "get_default_mesh");

}

}