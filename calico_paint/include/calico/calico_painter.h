#ifndef CALICO_CALICO_PAINTER_H
#define CALICO_CALICO_PAINTER_H
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <utility>
#include <atomic>
#include <mutex>
#include <memory>
#include "calico/gpu_resources.h"
#include "calico/gpu_data.h"

namespace calico
{
class CalicoBrush;

class CalicoPainter : public RefCounted
{
	GDCLASS(CalicoPainter, RefCounted)
public:
	CalicoPainter();
	~CalicoPainter();
	
	void set_mesh(const Ref<ArrayMesh>& i_mesh, int32_t i_surface = 0);
	void set_target_texture(const Ref<Texture2D>& i_target);
	void set_workspace_size(Vector2i i_size);
	void set_camera_data(const Transform3D& i_camera_transform, const Projection& i_projection);
	void set_model_matrix(const Transform3D& i_model_transform);
	bool set_brush_data(const Ref<CalicoBrush>& i_brush);
	void set_brush_data(gpu::Brush i_brush);
	/*
		Packed* Array should be passed by reference.Expected data : data should represent segments.This is a list of segment. 
		Each segment is composed of two data points, each containing 5 floats (position(x, y), tilt x, tilt y, current strength). 
		The current strength must combine the brush strength with the input strength (or not??? and brush data will store brush strength as well. Final strength = brush strength * input strength)
	*/ 
	void push_strokes(PackedFloat32Array i_data);
	void push_strokes(const LocalVector<gpu::StrokeSegment>& i_strokes);
	// cancel pending work
	void cancel();
	// commit pending work: copy the work texture onto the target texture and clear all pending data
	void commit();
	// flush data: accumulate stroke data into the stroke overlay, apply the strokes to the work texture
	void flush();

	static bool is_mesh_compatible(const Ref<Mesh>& i_mesh, uint32_t i_surface);
	
	Ref<Texture2DRD> get_depth_texture() const;
	Ref<Texture2DRD> get_work_texture() const;
	Ref<Texture2DRD> get_stroke_overlay_texture() const;
private:

	static void _bind_methods();
	LocalVector<gpu::StrokeSegment> strokes;
	
	class PainterImpl;
	std::shared_ptr<PainterImpl> pimpl;

	Ref<Texture2DRD> depth;
	Ref<Texture2DRD> work;
	Ref<Texture2DRD> overlay;
};
}

#endif // CALICO_CALICO_PAINTER_H
