#include "calico/calico_brush.h"
#include <godot_cpp/core/math.hpp>

using namespace godot;

namespace calico
{
CalicoBrush::CalicoBrush()
	: brush{ 
		.radius = 1.f, 
		.opacity = 1.f, 
		.size_pressure = .95f,
		.opacity_pressure = .0f,
		.modulate_color = {.x = 1.f, .y = 1.f, .z = 1.f, .w = 1.f} 
	}
{
}

CalicoBrush::~CalicoBrush()
{

}
void CalicoBrush::set_radius(float i_radius)
{
	brush.radius = Math::max(0.f, i_radius);
}
void CalicoBrush::set_size_pressure_weight(float i_weight)
{
	brush.size_pressure = Math::clamp(i_weight, 0.f, 1.f);
}
void CalicoBrush::set_opacity_pressure_weight(float i_weight)
{
	brush.opacity_pressure = Math::clamp(i_weight, 0.f, 1.f);
}

void CalicoBrush::set_opacity(float i_opacity)
{
	brush.opacity = Math::clamp(i_opacity, 0.f, 1.f);
}

void CalicoBrush::set_modulate_color(godot::Color i_modulate_color)
{
	brush.modulate_color.x = i_modulate_color.r;
	brush.modulate_color.y = i_modulate_color.g;
	brush.modulate_color.z = i_modulate_color.b;
	brush.modulate_color.w = i_modulate_color.a;
}

void CalicoBrush::copy_from(const Ref<CalicoBrush>& i_preset)
{
	brush = i_preset->brush;
}

void CalicoBrush::_bind_methods()
{
	ClassDB::bind_method(D_METHOD("set_radius", "i_radius"), &CalicoBrush::set_radius);
	ClassDB::bind_method(D_METHOD("get_radius"), &CalicoBrush::get_radius);
	ClassDB::bind_method(D_METHOD("set_opacity", "i_opacity"), &CalicoBrush::set_opacity);
	ClassDB::bind_method(D_METHOD("get_opacity"), &CalicoBrush::get_opacity);
	ClassDB::bind_method(D_METHOD("set_modulate_color", "i_modulate_color"), &CalicoBrush::set_modulate_color);
	ClassDB::bind_method(D_METHOD("get_modulate_color"), &CalicoBrush::get_modulate_color);
	ClassDB::bind_method(D_METHOD("set_size_pressure_weight", "i_weight"), &CalicoBrush::set_size_pressure_weight);
	ClassDB::bind_method(D_METHOD("get_size_pressure_weight"), &CalicoBrush::get_size_pressure_weight);
	ClassDB::bind_method(D_METHOD("set_opacity_pressure_weight", "i_weight"), &CalicoBrush::set_opacity_pressure_weight);
	ClassDB::bind_method(D_METHOD("get_opacity_pressure_weight"), &CalicoBrush::get_opacity_pressure_weight);
	ClassDB::bind_method(D_METHOD("copy_from", "i_preset"), &CalicoBrush::copy_from);
	
	
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "radius"), "set_radius", "get_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "opacity"), "set_opacity", "get_opacity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "size_pressure_weight"), "set_size_pressure_weight", "get_size_pressure_weight");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "opacity_pressure_weight"), "set_opacity_pressure_weight", "get_opacity_pressure_weight");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "modulate_color"), "set_modulate_color", "get_modulate_color");
}
}
