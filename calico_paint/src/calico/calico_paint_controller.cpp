#include "calico/calico_paint_controller.h"
#include "calico/calico_input_actions.h"
#include "calico/calico_painter.h"
#include "calico/calico_brush.h"
#include <godot_cpp/classes/sub_viewport_container.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include "calico/rd_context.h"

using namespace godot;

namespace calico
{

constexpr static const char* MESH_CHANGED = "mesh_changed";
CalicoPaintController::CalicoPaintController()
{
	stroke_builder.setup(1, 0.f);
	uv_texture = memnew(Texture2DRD);
	display_material = memnew(StandardMaterial3D);
	display_material->set_shading_mode(BaseMaterial3D::SHADING_MODE_PER_PIXEL);
	display_material->set_cull_mode(BaseMaterial3D::CULL_BACK);
	display_material->set_depth_draw_mode(BaseMaterial3D::DEPTH_DRAW_ALWAYS);
	display_material->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, uv_texture);
	display_material->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	
	brush = memnew(CalicoBrush);
	brush->set_radius(16.f);
	
}
CalicoPaintController::~CalicoPaintController()
{
}
void CalicoPaintController::_ready()
{
	initialized = false;
	
	// initialze paint session
	paint_session = memnew(CalicoPainter);

	ERR_FAIL_NULL_MSG(camera, "missing camera");
	ERR_FAIL_COND(!camera->is_inside_tree());
	
	// setup camera
	
	camera->make_current();
	camera_viewport = camera->get_viewport();
	Error err = camera_viewport->connect("size_changed", callable_mp(this, &CalicoPaintController::viewport_resized));
	ERR_FAIL_COND_MSG(err != OK, "failed to bind viewport size_changed()");
	
	// construct orbit
	orbit = OrbitCamera{ camera->get_global_position(), mesh_instance ? mesh_instance->get_global_position() : Vector3{ 0.f, 0.f, 0.f } };
	camera->set_global_transform(orbit.transform());
	
	// handle viewport / subviewport
	viewport_container = cast_to<SubViewportContainer>(camera_viewport->get_parent());
	if (viewport_container)
	{
		ERR_FAIL_COND_MSG(viewport_container->get_viewport() != get_viewport(), "painter and viewport controller must be in the same viewport");
		// stretch is required to adapt to size changes for a viewport container
		viewport_container->set_stretch(true);
		viewport_container->set_stretch_shrink(1); // use 1: do not change resolution
	}
	ERR_FAIL_COND_MSG(!viewport_container && camera_viewport != get_viewport(), "if no subviewport, camera and painter must be in the same viewport");
	
	update_workspace_extent();
	
	ERR_FAIL_NULL_MSG(mesh_instance, "missing mesh instance");
	mesh_instance->set_material_override(display_material);
	if (active_mesh.is_valid())
	{
		paint_session->set_mesh(active_mesh, 0);
	}
	else
	{
		set_mesh(default_mesh);
	}
	
	
	// create uv texture
	recreate_target_texture(uv_texture_size);
	
	// send camera update
	update_camera_data();
	
	initialized = true;
}

void CalicoPaintController::_process(double delta)
{
	if (!initialized) [[unlikely]]
	{
		return;
	}
	
	update_stabilizer(delta);
	// flush any pending strokes
	update_paint_session();
}

void CalicoPaintController::update_stabilizer(double delta)
{
	if (input_mode != INPUT_MODE_PAINT || painted_since_tick)
	{
		// not painting or we pushed a sample
		painted_since_tick = false;
		paint_elapsed_since_sample = 0.;
		return;
	}

	// accumulate
	paint_elapsed_since_sample += delta;
	
	// while the accumulated time is still above the idle threshold, push as many samples as possible (paying PAINT_REPEAT_INTERVAL_S time each time)
	// this ensures that paint_elapsed_since_sample is in [PAINT_IDLE_THRESHOLD_S - PAINT_REPEAT_INTERVAL_S, PAINT_IDLE_THRESHOLD_S)  after this function
	while (paint_elapsed_since_sample >= PAINT_IDLE_THRESHOLD_S)
	{
		stroke_builder.repeat_last_sample();
		paint_elapsed_since_sample -= PAINT_REPEAT_INTERVAL_S;
	}
}

void CalicoPaintController::stroke_stabilizer_set_sample_count(uint32_t i_count)
{
	ERR_FAIL_COND_MSG(stroke_builder.has_pending_strokes(), "cannot change stabilizer parameters while there are pending strokes");
	stroke_builder.setup(i_count, stroke_builder.get_leash_length());
}

void CalicoPaintController::stroke_stabilizer_set_leash_length(float i_leash)
{
	ERR_FAIL_COND_MSG(stroke_builder.has_pending_strokes(), "cannot change stabilizer parameters while there are pending strokes");
	stroke_builder.setup(stroke_builder.get_sample_count(), i_leash);
}


Vector2 CalicoPaintController::to_paint_position(const Vector2& i_pos) const
{
	return viewport_container ? viewport_container->make_canvas_position_local(i_pos) : i_pos;
}

void CalicoPaintController::recreate_target_texture(Vector2i i_size, RenderingDevice::DataFormat i_format /* = RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT*/)
{
	RENDER_THREAD_DISPATCH(
		[uv_sz = i_size, fmt = i_format, uv_texture = uv_texture, painter = paint_session, display_material = display_material]() -> void
		{
			RDContext ctx;
			ctx.rd = RenderingServer::get_singleton()->get_rendering_device();
			RID tex_res = ctx.create_texture2d(fmt, uv_sz, RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT);
			ctx.rd->texture_clear(tex_res, Color{ 0.f, 0.f, 0.f, 1.f }, 0, 1, 0, 1);
			RID old_texture = uv_texture->get_texture_rd_rid();
			uv_texture->set_texture_rd_rid(tex_res);
			painter->set_target_texture(uv_texture); // if old_texture is valid, this does not destroy the texture RID and bound materials update the value
			ctx.texture_destroy(old_texture); // clear old texture if any

			// replace texture: work texture is reset to RID() and to a valid texture. This destroys the texture RID(which is not the texture RD RID...) and recreates it 
			// reset the material texture. Another solution could be to keep the old work texture alive until the new one is ready and swap it 
			display_material->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, painter->get_work_texture());
		}
	);
}

void CalicoPaintController::_notification(int what)
{
	switch (what)
	{
		case NOTIFICATION_PREDELETE:
		{
			cleanup();
			return;
		}
	}
}

void CalicoPaintController::cleanup()
{
	// no need to unbind during deletion in godot
	camera_viewport = nullptr;
	viewport_container = nullptr;
	paint_session = nullptr;
	active_mesh = nullptr;
	input_mode = INPUT_MODE_NONE;
	
	RENDER_THREAD_DISPATCH(
	   [uv_texture=uv_texture]()->void
	   {
		   RDContext ctx;
		   ctx.rd = RenderingServer::get_singleton()->get_rendering_device();
		   RID rid = uv_texture->get_texture_rd_rid();
		   uv_texture->set_texture_rd_rid(RID{});
		   ctx.texture_destroy(rid);
	   }
	);
	
	
	initialized = false;
}

void CalicoPaintController::_unhandled_input(const Ref<InputEvent>& p_event)
{
	if (!initialized) [[unlikely]]
	{
		return;
	}
	
	// TODO: refactor. Maybe an array of actions accessed by input_mode? Actions = 2 functions : select() update() ?
	const CalicoInputActions& actions = CalicoInputActions::get_default_actions();
	if (input_mode == INPUT_MODE_PAINT)
	{
		if (p_event->is_action_released(actions.paint))
		{
			if (stroke_builder.is_empty())
			{
				// mouse was not moved during painting. Push a sample with max pressure and no tilt
				// read the position from the event: at the time of writing,the viewport one can be wrong/stale when using a pen (see https://github.com/godotengine/godot/pull/123211)
				const Ref<InputEventMouse> mouse_evt = p_event;
				const Vector2 raw = mouse_evt.is_valid() ? mouse_evt->get_position() : get_viewport()->get_mouse_position();
				const Vector2 pos = to_paint_position(raw);
				stroke_builder.add_sample(pos, Vector2(0.f, 0.f), 1.f);
			}
			painted_since_tick = false;
			request_commit();
			input_mode = INPUT_MODE_NONE;
			Input::get_singleton()->set_use_accumulated_input(true); // no longer painting: return to accumulated inputs
		}
		
		Ref<InputEventMouseMotion> mm_evt = p_event;
		if (mm_evt.is_valid())
		{
			// if there is a viewport container, convert input into its space
			const Vector2 pos = to_paint_position(mm_evt->get_position());
			stroke_builder.add_sample(pos, mm_evt->get_tilt(), mm_evt->get_pressure());
			painted_since_tick = true;
		}
		return;
	}
	else if (input_mode == INPUT_MODE_CAMERA_ROT)
	{
		if (p_event->is_action_released(actions.camera_rot))
		{
			camera->set_global_transform(orbit.transform());
			update_camera_data();
			input_mode = INPUT_MODE_NONE;
		}
		
		Ref<InputEventMouseMotion> mm_evt = p_event;
		if (mm_evt.is_valid())
		{
			constexpr float ORBIT_SENSITIVITY = .2f / Math::TAU;
			Vector2 rel_pos = mm_evt->get_relative();
			orbit.orbit(rel_pos * ORBIT_SENSITIVITY);
			camera->set_global_transform(orbit.transform());
		}
		return;
	}
	else if (input_mode == INPUT_MODE_CAMERA_PAN)
	{
		if (p_event->is_action_released(actions.camera_pan))
		{
			camera->set_global_transform(orbit.transform());
			update_camera_data();
			input_mode = INPUT_MODE_NONE;
		}
		Ref<InputEventMouseMotion> mm_evt = p_event;
		if (mm_evt.is_valid())
		{
			constexpr float PAN_SENSITIVITY = 1e-3f;
			Vector2 rel_pos = mm_evt->get_relative();
			orbit.pan(rel_pos * PAN_SENSITIVITY);
			camera->set_global_transform(orbit.transform());
		}
		return;
	}

	if (p_event->is_action_pressed(actions.paint))
	{
		input_mode = INPUT_MODE_PAINT;
		// update brush before painting
		paint_session->set_brush_data(brush->data());
		Input::get_singleton()->set_use_accumulated_input(false); // read raw input from mouse/pen when painting
		
	}
	else if (p_event->is_action_pressed(actions.camera_rot, false, true))
	{
		if (camera)
		{
			input_mode = INPUT_MODE_CAMERA_ROT;
		}
	}
	else if (p_event->is_action_pressed(actions.camera_pan, false, true))
	{
		if (camera)
		{
			input_mode = INPUT_MODE_CAMERA_PAN;
		}
	}
	else if (Ref<InputEventMouseButton> mb_evt = p_event; mb_evt.is_valid())
	{
		if (camera)
		{
			int dir = 0;
			float factor = mb_evt->get_factor();
			if (factor <= 0.f)
			{
				// if unsupported, use 1
				factor = 1.f;
			}
			MouseButton button = mb_evt->get_button_index();
			if (button == MouseButton::MOUSE_BUTTON_WHEEL_UP)
			{
				dir = 1;
			}
			else if (button == MOUSE_BUTTON_WHEEL_DOWN)
			{
				dir = -1;
			}
			
			if (dir != 0)
			{
				orbit.zoom(factor * dir);
				camera->set_global_transform(orbit.transform());
				update_camera_data();
			}
		}
	}
}

void CalicoPaintController::set_mesh(const Ref<ArrayMesh>& i_mesh)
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

	if (mesh_instance)
	{
		mesh_instance->set_mesh(active_mesh);
	}
	
	emit_signal(MESH_CHANGED);
}

void CalicoPaintController::set_mesh_instance(MeshInstance3D* i_instance)
{
	mesh_instance = i_instance;
	if (mesh_instance)
	{
		mesh_instance->set_mesh(active_mesh);
	}
	update_configuration_warnings();
}

void CalicoPaintController::set_default_mesh(const Ref<ArrayMesh>& i_mesh)
{
	default_mesh = nullptr;
	if (CalicoPainter::is_mesh_compatible(i_mesh, 0))
	{
		default_mesh = i_mesh;
	}
}

void CalicoPaintController::set_uv_texture_size(Vector2i i_uv_sz)
{
	uv_texture_size = i_uv_sz.max(Vector2i{ 0, 0 });

	recreate_target_texture(uv_texture_size);

}

Ref<Texture2D> CalicoPaintController::get_target_texture() const
{
	return uv_texture;
}

void CalicoPaintController::set_camera(Camera3D* i_camera)
{
	camera = i_camera;
	update_camera_data();

	update_configuration_warnings();
}
void CalicoPaintController::update_camera_data()
{
	if (camera && paint_session.is_valid())
	{
		paint_session->set_camera_data(camera->get_global_transform(), camera->get_camera_projection());
	}
}


void CalicoPaintController::viewport_resized()
{
	// TODO: maybe do not recreate at each resize but only when resizing stops for a few ms (i.e. it is stable)?
	update_workspace_extent();
	// update camera data
	if (camera)
	{
		update_camera_data();
	}
}

 void CalicoPaintController::update_workspace_extent()
{
	 Vector2i size{ 0, 0 };
	 if (viewport_container)
	 {
		 size = viewport_container->get_size();
	 }
	 else if (camera_viewport)
	 {
		 if (Window* wnd = cast_to<Window>(camera_viewport))
		 {
			 size = wnd->get_size();
		 }
	 }
	 
	 if (size != workspace_extent)
	 {
		 workspace_extent = size;
		 if (paint_session.is_valid())
		 {
			 paint_session->set_workspace_size(workspace_extent);
		 }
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
	ClassDB::bind_method(D_METHOD("get_mesh"), &CalicoPaintController::get_mesh);
	ClassDB::bind_method(D_METHOD("get_brush"), &CalicoPaintController::get_brush);
	ClassDB::bind_method(D_METHOD("set_camera", "i_camer"), &CalicoPaintController::set_camera);
	ClassDB::bind_method(D_METHOD("get_camera"), &CalicoPaintController::get_camera);
	ClassDB::bind_method(D_METHOD("set_uv_texture_size", "i_uv_texture_size"), &CalicoPaintController::set_uv_texture_size);
	ClassDB::bind_method(D_METHOD("get_uv_texture_size"), &CalicoPaintController::get_uv_texture_size);
	ClassDB::bind_method(D_METHOD("get_target_texture"), &CalicoPaintController::get_target_texture);
	ClassDB::bind_method(D_METHOD("set_mesh_instance", "i_instance"), &CalicoPaintController::set_mesh_instance);
	ClassDB::bind_method(D_METHOD("get_mesh_instance"), &CalicoPaintController::get_mesh_instance);
	ClassDB::bind_method(D_METHOD("stroke_stabilizer_set_sample_count", "i_count"), &CalicoPaintController::stroke_stabilizer_set_sample_count);
	ClassDB::bind_method(D_METHOD("stroke_stabilizer_get_sample_count"), &CalicoPaintController::stroke_stabilizer_get_sample_count);
	ClassDB::bind_method(D_METHOD("stroke_stabilizer_set_leash_length", "i_leash"), &CalicoPaintController::stroke_stabilizer_set_leash_length);
	ClassDB::bind_method(D_METHOD("stroke_stabilizer_get_leash_length"), &CalicoPaintController::stroke_stabilizer_get_leash_length);
	
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "default_mesh", PROPERTY_HINT_RESOURCE_TYPE, ArrayMesh::get_class_static(), PROPERTY_USAGE_DEFAULT), "set_default_mesh", "get_default_mesh");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "camera", PROPERTY_HINT_NODE_TYPE, "", PROPERTY_USAGE_DEFAULT, Camera3D::get_class_static()), "set_camera", "get_camera");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2I, "uv_texture_size", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT), "set_uv_texture_size", "get_uv_texture_size");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "mesh_instance", PROPERTY_HINT_NODE_TYPE, "", PROPERTY_USAGE_DEFAULT, MeshInstance3D::get_class_static()), "set_mesh_instance", "get_mesh_instance");

	ADD_SIGNAL(MethodInfo(MESH_CHANGED));

	ADD_GROUP("Stroke Stabilizer", "stroke_stabilizer");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "stroke_stabilizer_sample_count"), "stroke_stabilizer_set_sample_count", "stroke_stabilizer_get_sample_count");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "stroke_stabilizer_leash_length"), "stroke_stabilizer_set_leash_length", "stroke_stabilizer_get_leash_length");

}

PackedStringArray CalicoPaintController::_get_configuration_warnings() const
{
	PackedStringArray warnings{};
	if (!mesh_instance)
	{
		warnings.push_back("missing mesh instance");
	}
	if (!camera)
	{
		warnings.push_back("missing camera");
	}
	else
	{
		if (camera->is_inside_tree())
		{
			Viewport* vp = camera->get_viewport();
			if (mesh_instance && mesh_instance->is_inside_tree() && vp != mesh_instance->get_viewport())
			{
				warnings.push_back("mesh instance and camera must be in the same viewport");
			}
		}
	}
	return warnings;
}


}
