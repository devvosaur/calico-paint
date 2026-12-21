#ifndef CALICO_CALICO_PAINT_CONTROLLER_H
#define CALICO_CALICO_PAINT_CONTROLLER_H
#include "calico/godot_types.h"
#include "calico/stroke_builder.h"
#include "calico/gpu_data.h"
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/array_mesh.hpp>


namespace calico
{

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
	Camera3D* get_camera() { return camera; }
	SubViewportContainer* get_viewport_container() { return viewport_container; }
	void set_camera(Camera3D* i_camera);
	void set_viewport_container(SubViewportContainer* i_viewport_container);
private:
	static Vector2i calculate_workspace_extent_from_container(const SubViewportContainer* i_viewport_container);
	void set_workspace_extent(Vector2i i_extent);
	void update_paint_session(bool commit = false);
	void request_commit();
	static void _bind_methods();

	enum InputMode
	{
		INPUT_MODE_NONE,
		INPUT_MODE_PAINT
	};

	Ref<ArrayMesh> default_mesh = nullptr;
	Camera3D* camera = nullptr;
	SubViewportContainer* viewport_container = nullptr;

	Ref<CalicoPainter> paint_session = nullptr;
	Ref<Mesh> active_mesh = nullptr;
	Vector2i workspace_extent = Vector2i{ 0, 0 };
	Vector2i uv_extent = Vector2i{ 0, 0 };
	StrokeBuilder stroke_builder = StrokeBuilder{};
	LocalVector<gpu::StrokeSegment> stroke_buffer = {};
	InputMode input_mode = INPUT_MODE_NONE;
	
};
}

#endif // CALICO_CALICO_PAINT_CONTROLLER_H