#ifndef CALICO_CALICO_BRUSH_H
#define CALICO_CALICO_BRUSH_H
#include <godot_cpp/classes/resource.hpp>
#include "calico/godot_types.h"
#include "calico/gpu_data.h"

namespace calico
{

class CalicoBrush : public Resource
{
	GDCLASS(CalicoBrush, Resource)
public:
	CalicoBrush();
	~CalicoBrush();
	void set_radius(float i_radius);
	void set_opacity(float i_opacity);
	void set_modulate_color(godot::Color i_modulate_color);
	void set_size_pressure_weight(float i_weight);
	void set_opacity_pressure_weight(float i_weight);
	gpu::Brush data() const { return brush; }
	void copy_from(const Ref<CalicoBrush>& i_preset);
private:
	static void _bind_methods();

	gpu::Brush brush;
};
}

#endif // CALICO_CALICO_BRUSH_H
