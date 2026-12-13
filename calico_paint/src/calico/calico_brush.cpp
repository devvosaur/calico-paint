#include "calico/calico_brush.h"
#include <godot_cpp/core/math.hpp>

using namespace godot;

namespace calico
{
CalicoBrush::CalicoBrush()
	: brush{ .radius = 1.f, .opacity = 1.f  }
{
}

CalicoBrush::~CalicoBrush()
{

}
void CalicoBrush::set_radius(float i_radius)
{
	brush.radius = Math::max(0.f, i_radius);
}
void CalicoBrush::set_opacity(float i_opacity)
{
	brush.opacity = Math::clamp(i_opacity, 0.f, 1.f);
}


void CalicoBrush::_bind_methods()
{
	ClassDB::bind_method(D_METHOD("set_radius", "i_radius"), &CalicoBrush::set_radius);
	ClassDB::bind_method(D_METHOD("set_opacity", "i_opacity"), &CalicoBrush::set_opacity);
}
}