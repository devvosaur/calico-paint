#[vertex]
#version 450
#include "res://addons/calico_paint/shaders/rd/shader_data_model"
#include "res://addons/calico_paint/shaders/rd/shader_structs" 

layout(location=VERT_ATTR_UV) in vec2 uv;
void main()
{
    // to UV space
    gl_Position = vec4(uv * 2.f - 1.f, 0.f, 1.f);
}

#[fragment]

#version 450
#include "res://addons/calico_paint/shaders/rd/shader_data_model"
#include "res://addons/calico_paint/shaders/rd/shader_structs" 

layout(push_constant, std430) uniform PushConstants 
{
    vec4 color;
};

layout(location=0) out vec4 out_color;

void main()
{
    out_color = color;
}