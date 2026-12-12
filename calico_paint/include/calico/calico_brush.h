#ifndef CALICO_CALICO_BRUSH_H
#define CALICO_CALICO_BRUSH_H
#include <godot_cpp/classes/ref_counted.hpp>
#include "calico/godot_types.h"
#include "calico/gpu_data.h"

namespace calico
{

class CalicoBrush : public RefCounted
{
	GDCLASS(CalicoBrush, RefCounted)
public:
	CalicoBrush();
	~CalicoBrush();
	void set_radius(float i_radius);
	void set_opacity(float i_opacity);
	gpu::Brush data() const { return brush; }
private:
	static void _bind_methods();

	gpu::Brush brush;
};
}

#endif // CALICO_CALICO_BRUSH_H