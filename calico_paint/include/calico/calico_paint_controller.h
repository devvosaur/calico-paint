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
#include <godot_cpp/classes/rendering_device.hpp>

namespace calico
{
using godot::StandardMaterial3D;
class CalicoPainter;
class CalicoBrush;

class CalicoPaintController : public Node
{
	GDCLASS(CalicoPaintController, Node)
public:
	CalicoPaintController();
	~CalicoPaintController();

	virtual void _ready() override;
	virtual void _process(double delta) override;
	virtual void _unhandled_input(const Ref<InputEvent>& p_event) override;
	
	Ref<CalicoBrush> get_brush() const { return brush; }
	Ref<Mesh> get_mesh() const { return active_mesh; }
	void set_mesh(const Ref<ArrayMesh>& i_mesh);
	void set_default_mesh(const Ref<ArrayMesh>& i_mesh);
	Ref<ArrayMesh> get_default_mesh() const { return default_mesh; }
	Camera3D* get_camera() const { return camera; }
	void set_camera(Camera3D* i_camera);
	void set_uv_texture_size(Vector2i i_uv_sz);
	Vector2i get_uv_texture_size() const { return uv_texture_size; }
	Ref<Texture2D> get_target_texture() const;
	void set_mesh_instance(MeshInstance3D* i_instance);
	MeshInstance3D* get_mesh_instance() const { return mesh_instance; }
	virtual PackedStringArray _get_configuration_warnings() const override;

	uint32_t stroke_stabilizer_get_sample_count() const { return stroke_builder.get_sample_count(); }
	float stroke_stabilizer_get_leash_length() const { return stroke_builder.get_leash_length(); }
	void stroke_stabilizer_set_sample_count(uint32_t i_count);
	void stroke_stabilizer_set_leash_length(float i_leash);
private:
	Vector2 to_paint_position(const Vector2& i_pos) const;
	void recreate_target_texture(Vector2i i_size, RenderingDevice::DataFormat i_format = RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT);
	void _notification(int what);
	void cleanup();
	void update_workspace_extent();
	void viewport_resized();
	void update_camera_data();
	void update_stabilizer(double delta);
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
	MeshInstance3D* mesh_instance = nullptr;
	Vector2i uv_texture_size = Vector2i{ 2048, 2048 };
	Ref<Texture2DRD> uv_texture = nullptr;
	Viewport* camera_viewport = nullptr;
	SubViewportContainer* viewport_container = nullptr;

	Ref<CalicoPainter> paint_session = nullptr;
	Ref<CalicoBrush> brush = nullptr;
	Ref<Mesh> active_mesh = nullptr;
	Ref<StandardMaterial3D> display_material = nullptr;
	Vector2i workspace_extent = Vector2i{ 0, 0 };
	Vector2i uv_extent = Vector2i{ 0, 0 };
	StrokeBuilder stroke_builder = StrokeBuilder{};
	LocalVector<gpu::StrokeSegment> stroke_buffer = {};
	OrbitCamera orbit = OrbitCamera{};
	
	InputMode input_mode = INPUT_MODE_NONE;
	bool painted_since_tick = false; // whether, during painting, a sample was pushed to the stabilizer, regardless of whether it was accepted or not
	double paint_elapsed_since_sample = 0.f; // elapsed time since last sample in paint mode. Used to push samples when the mouse does not move and the last stroke is still far from the mouse location

	bool initialized = false;
	

	// PAINT_IDLE_THRESHOLD_S is the time interval used to detect whether the mouse is idle while painting
	static constexpr double PAINT_IDLE_THRESHOLD_S = 30e-3; // seconds
	// PAINT_REPEAT_INTERVAL_S is the time interval used to repeat the last (valid) sample when idle. This matches a slow 125 Hz mouse.
	static constexpr double PAINT_REPEAT_INTERVAL_S = 1.0 / 125.0;
};
}

#endif // CALICO_CALICO_PAINT_CONTROLLER_H
