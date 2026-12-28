#[vertex]
#version 450

// quad in ndc XYZ coordinates
const vec3 fullscreen_quad[6] = {
    vec3(-1.f, -1.f, 0.f), vec3(1.f, -1.f, 0.f), vec3(-1.f, 1.f, 0.f),  // top-left, top-right, bottom-left 
    vec3(-1.f, 1.f, 0.f), vec3(1.f, -1.f, 0.f), vec3(1.f, 1.f, 0.f) // bottom-left, top-right, bottom-right 
};

layout(location=0) out vec2 uv;

void main()
{
    vec3 vertex = fullscreen_quad[gl_VertexIndex];
    gl_Position = vec4(vertex, 1.f);
    uv = vertex.xy * .5f + .5f; // -1,1 to [0,1]
}

#[fragment]
#version 450

#include "res://addons/calico_paint/shaders/rd/shader_data_model"
#include "res://addons/calico_paint/shaders/rd/shader_structs"
#include "res://addons/calico_paint/shaders/rd/shader_defs"

layout(set=SET_ID, binding=BIND_LIN_SAMPLER) uniform sampler lin_sampler;

layout(set=SET_ID, binding=BIND_BRUSH_DATA, std430) readonly buffer BrushBuffer
{
    Brush brush;
};

layout(set=SET_ID, binding=BIND_SRC_TEX) uniform texture2D src_texture;

layout(set=SET_ID, binding=BIND_STAMP_UV_TEX) uniform texture2D stamp_uv_texture;

layout(set=SET_ID, binding=BIND_UV_DILATION_MAP_IMG, UV_DILATION_MAP_FMT) uniform iimage2D uv_dilation_map;


layout(location=0) in vec2 uv;
layout(location=0) out vec4 out_color;


// from https://en.wikipedia.org/wiki/Alpha_compositing
vec4 alpha_composite_a_over_b(vec3 c_a, vec3 c_b, float alpha_a, float alpha_b)
{
    float a = alpha_a + alpha_b * (1.f - alpha_a);
    if (a > EPSILON)
    {
        vec3 c = (c_a * alpha_a + c_b * alpha_b * (1.f - alpha_a)) / a;
        return vec4(c, a);
    }
    return vec4(0.f, 0.f, 0.f, a);
}

void main()
{
    vec2 dilation_uv = uv;
    ivec2 offset = imageLoad(uv_dilation_map, ivec2(gl_FragCoord.xy)).rg;
    if (offset.x != INVALID_OFFSET_I8 && offset.y != INVALID_OFFSET_I8)
    {
        // move the uv to the nearest island texel
        vec2 delta_uv = vec2(offset) / vec2(imageSize(uv_dilation_map));
        dilation_uv += delta_uv;
    }

    vec4 src = textureLod(sampler2D(src_texture, lin_sampler), dilation_uv, 0.f);
    float brush_strength = textureLod(sampler2D(stamp_uv_texture, lin_sampler), dilation_uv, 0.f).r;
    vec4 brush_color = vec4(brush.modulate_color.rgb, brush.modulate_color.a * brush_strength);

    out_color = alpha_composite_a_over_b(brush_color.rgb, src.rgb, brush_color.a, src.a);
}