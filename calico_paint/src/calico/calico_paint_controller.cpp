#include "calico/calico_paint_controller.h"
#include "calico/calico_input_actions.h"
#include "calico/calico_painter.h"
#include <godot_cpp/classes/sub_viewport_container.hpp>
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
CalicoPaintController::CalicoPaintController()
{
	stroke_builder.setup(1, 0.f);
	uv_texture = memnew(Texture2DRD);
	display_material = memnew(StandardMaterial3D);
	display_material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	display_material->set_cull_mode(BaseMaterial3D::CULL_BACK);
	display_material->set_depth_draw_mode(BaseMaterial3D::DEPTH_DRAW_ALWAYS);
	display_material->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, uv_texture);
}
CalicoPaintController::~CalicoPaintController()
{
}
void CalicoPaintController::_ready()
{
	
	
	// initialze paint session
	paint_session = memnew(CalicoPainter);
	paint_session->set_brush_data(gpu::Brush{ .radius = 32.f, .opacity = 1.f, .size_pressure = .95f, .opacity_pressure = 0.f, .modulate_color = gpu::vec4{.x = 1.f, .y = 1.f, .z = 1.f, .w = 1.f } });
	paint_session->set_workspace_size(workspace_extent);
	if (mesh_instance)
	{
		mesh_instance->set_material_override(display_material);
	}
	
	if (active_mesh.is_valid())
	{
		paint_session->set_mesh(active_mesh, 0);
	}
	else
	{
		set_mesh(default_mesh);
	}
	
	
	RENDER_THREAD_DISPATCH(
	   [uv_sz=uv_texture_size, uv_texture=uv_texture, painter=paint_session, display_material=display_material]()->void
	   {
		   RDContext ctx;
		   ctx.rd = RenderingServer::get_singleton()->get_rendering_device();
		   RID tex_res = ctx.create_texture2d(RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT, uv_sz, RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT);
		   ctx.rd->texture_clear(tex_res, Color{0.f, 0.f, 0.f, 0.f }, 0, 1, 0, 1);
		   uv_texture->set_texture_rd_rid(tex_res);
		   painter->set_target_texture(uv_texture);
		   
		   display_material->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, painter->get_work_texture());
	   }
	);
	
	// initialize orbit camera
	if (camera)
	{
		orbit = OrbitCamera{ camera->get_global_position(), mesh_instance ? mesh_instance->get_global_position() : Vector3{ 0.f, 0.f, 0.f } };
		camera->set_global_transform(orbit.transform());
	}
	
	update_camera_data();
	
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
	
	RENDER_THREAD_DISPATCH(
	   [uv_texture=uv_texture, painter=paint_session]()->void
	   {
		   RDContext ctx;
		   ctx.rd = RenderingServer::get_singleton()->get_rendering_device();
		   RID rid = uv_texture->get_texture_rd_rid();
		   ctx.texture_destroy(rid);
		   uv_texture->set_texture_rd_rid(RID{});
	   }
	);
}

void CalicoPaintController::_unhandled_input(const Ref<InputEvent>& p_event)
{
	// TODO: refactor. Maybe an array of actions accessed by input_mode? Actions = 2 functions : select() update() ? 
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

	if (mesh_instance)
	{
		mesh_instance->set_mesh(active_mesh);
	}
}

void CalicoPaintController::set_mesh_instance(MeshInstance3D* i_instance)
{
	mesh_instance = i_instance;
	if (mesh_instance)
	{
		mesh_instance->set_mesh(active_mesh);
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

void CalicoPaintController::set_uv_texture_size(Vector2i i_uv_sz)
{
	uv_texture_size = i_uv_sz.max(Vector2i{ 0, 0 });
}

void CalicoPaintController::set_camera(Camera3D* i_camera)
{
	camera = i_camera;
	update_camera_data();
}
void CalicoPaintController::update_camera_data()
{
	if (camera && paint_session.is_valid())
	{
		paint_session->set_camera_data(camera->get_global_transform(), camera->get_camera_projection());
	}
}

void CalicoPaintController::set_viewport_container(SubViewportContainer* i_viewport_container)
{
	static const StringName resized_signal{ "resized" };
	if (viewport_container != i_viewport_container)
	{
		if (viewport_container)
		{
			viewport_container->disconnect(resized_signal, callable_mp(this, &CalicoPaintController::viewport_container_resized));
		}
	}
	viewport_container = i_viewport_container;
	if (viewport_container)
	{
		Error err = viewport_container->connect(resized_signal, callable_mp(this, &CalicoPaintController::viewport_container_resized));
		ERR_FAIL_COND_MSG(err != OK, "could not connect to viewport container resized() signal");
		viewport_container->set_stretch(true);
		viewport_container->set_stretch_shrink(1);
	}
	set_workspace_extent(calculate_workspace_extent_from_container(viewport_container));

}

void CalicoPaintController::viewport_container_resized()
{
	// TODO: maybe do not recreate at each resize but only when resizing stops for a few ms (i.e. it is stable)?
	set_workspace_extent(calculate_workspace_extent_from_container(viewport_container));
}

Vector2i CalicoPaintController::calculate_workspace_extent_from_container(const SubViewportContainer* i_viewport_container)
{
    if (i_viewport_container)
	{
		return i_viewport_container->get_size();
	}
	return Vector2i{ 0, 0 };
}

void CalicoPaintController::set_workspace_extent(Vector2i i_extent)
{
	if (workspace_extent == i_extent)
	{
		return;
	}
	workspace_extent = i_extent;
	if (paint_session.is_valid())
	{
		paint_session->set_workspace_size(workspace_extent);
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
	ClassDB::bind_method(D_METHOD("set_camera", "i_camer"), &CalicoPaintController::set_camera);
	ClassDB::bind_method(D_METHOD("get_camera"), &CalicoPaintController::get_camera);
	ClassDB::bind_method(D_METHOD("set_viewport_container", "i_viewport_container"), &CalicoPaintController::set_viewport_container);
	ClassDB::bind_method(D_METHOD("get_viewport_container"), &CalicoPaintController::get_viewport_container);
	ClassDB::bind_method(D_METHOD("set_uv_texture_size", "i_uv_texture_size"), &CalicoPaintController::set_uv_texture_size);
	ClassDB::bind_method(D_METHOD("get_uv_texture_size"), &CalicoPaintController::get_uv_texture_size);
	ClassDB::bind_method(D_METHOD("set_mesh_instance", "i_instance"), &CalicoPaintController::set_mesh_instance);
	ClassDB::bind_method(D_METHOD("get_mesh_instance"), &CalicoPaintController::get_mesh_instance);
	
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "default_mesh", PROPERTY_HINT_RESOURCE_TYPE, ArrayMesh::get_class_static(), PROPERTY_USAGE_DEFAULT), "set_default_mesh", "get_default_mesh");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "camera", PROPERTY_HINT_NODE_TYPE, "", PROPERTY_USAGE_DEFAULT, Camera3D::get_class_static()), "set_camera", "get_camera");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "viewport_container", PROPERTY_HINT_NODE_TYPE, "", PROPERTY_USAGE_DEFAULT, SubViewportContainer::get_class_static()), "set_viewport_container", "get_viewport_container");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2I, "uv_texture_size", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT), "set_uv_texture_size", "get_uv_texture_size");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "mesh_instance", PROPERTY_HINT_NODE_TYPE, "", PROPERTY_USAGE_DEFAULT, MeshInstance3D::get_class_static()), "set_mesh_instance", "get_mesh_instance");
	

}

}
