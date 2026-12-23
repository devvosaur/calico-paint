#ifndef CALICO_CALICO_PAINT_CONTROLLER_H
#define CALICO_CALICO_PAINT_CONTROLLER_H
#include "calico/godot_types.h"
#include "calico/stroke_builder.h"
#include "calico/gpu_data.h"
#include "calico/orbit_camera.h"
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>

namespace calico
{
using godot::StandardMaterial3D;
class CalicoPainter;

class CalicoPaintController : public Node
{
	GDCLASS(CalicoPaintController, Node)
public:
	CalicoPaintController();
	~CalicoPaintController();

	virtual void _ready() override;
	virtual void _process(double delta) override;
	virtual void _exit_tree() override;
	virtual void _unhandled_input(const Ref<InputEvent>& p_event) override;

	void set_mesh(Ref<ArrayMesh> i_mesh);
	void set_default_mesh(Ref<ArrayMesh> i_mesh);
	Ref<ArrayMesh> get_default_mesh() const { return default_mesh; }
	Camera3D* get_camera() const { return camera; }
	SubViewportContainer* get_viewport_container() const { return viewport_container; }
	void set_camera(Camera3D* i_camera);
	void set_viewport_container(SubViewportContainer* i_viewport_container);
	void set_uv_texture_size(Vector2i i_uv_sz);
	Vector2i get_uv_texture_size() const { return uv_texture_size; }
	void set_mesh_instance(MeshInstance3D* i_instance);
	MeshInstance3D* get_mesh_instance() const { return mesh_instance; }
private:
	void viewport_container_resized();
	static Vector2i calculate_workspace_extent_from_container(const SubViewportContainer* i_viewport_container);
	void set_workspace_extent(Vector2i i_extent);
	void update_camera_data();
	void update_paint_session(bool commit = false);
	void request_commit();
	static void _bind_methods();

	enum InputMode
	{
		INPUT_MODE_NONE,
		INPUT_MODE_PAINT,
		INPUT_MODE_CAMERA_ROT,
		INPUT_MODE_CAMERA_PAN
	};

	Ref<ArrayMesh> default_mesh = nullptr;
	Camera3D* camera = nullptr;
	SubViewportContainer* viewport_container = nullptr;
	MeshInstance3D* mesh_instance = nullptr;
	Vector2i uv_texture_size = Vector2i{ 2048, 2048 };
	Ref<Texture2DRD> uv_texture = nullptr;

	Ref<CalicoPainter> paint_session = nullptr;
	Ref<Mesh> active_mesh = nullptr;
	Ref<StandardMaterial3D> display_material = nullptr;
	Vector2i workspace_extent = Vector2i{ 0, 0 };
	Vector2i uv_extent = Vector2i{ 0, 0 };
	StrokeBuilder stroke_builder = StrokeBuilder{};
	LocalVector<gpu::StrokeSegment> stroke_buffer = {};
	OrbitCamera orbit = OrbitCamera{};
	
	InputMode input_mode = INPUT_MODE_NONE;
	
};
}

#endif // CALICO_CALICO_PAINT_CONTROLLER_H
