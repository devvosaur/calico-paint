#[compute]
#version 450
#include "res://addons/calico_paint/shaders/rd/shader_data_model"
#include "res://addons/calico_paint/shaders/rd/shader_structs"
#include "res://addons/calico_paint/shaders/rd/shader_defs"

#define DEBUG_BRUSH_NO_AA 0

layout(local_size_x=ACCUMULATE_WORKGROUP_DIM_X, local_size_y=ACCUMULATE_WORKGROUP_DIM_Y, local_size_z=1) in;


layout(set=SET_ID, binding=BIND_BRUSH_DATA, std430) readonly buffer BrushBuffer
{
    Brush brush;
};

layout(set=SET_ID, binding=BIND_STROKE_SEGMENTS, std430) readonly buffer StrokeBuffer
{
    StrokeSegment segments[];
};

layout(set=SET_ID, binding=BIND_STROKE_OVERLAY_IMG, STROKE_FMT) uniform image2D stroke_overlay;

layout(push_constant, std430) uniform PushConstants
{
    StrokeBatchInfo batch;
};




// pressure_weight == 0.f -> modifier = 1.f. pressure_weight == 1.f -> pressure. For intermediate values, lerp
float get_pressure_modifier(float pressure, float pressure_weight)
{
    return mix(1.f, pressure, pressure_weight);
}

float get_radius(float r, float pressure, float pressure_weight)
{
    return r * get_pressure_modifier(pressure, pressure_weight);
}

float get_opacity(float opacity, float pressure, float pressure_weight)
{
    return opacity * get_pressure_modifier(pressure, pressure_weight);
}


void main()
{
    ivec2 coords = ivec2(gl_GlobalInvocationID.xy) + batch.bb_min;
    ivec2 max_bounds = min(imageSize(stroke_overlay), batch.bb_max);
    if (coords.x < 0 || coords.y < 0 || coords.x >= max_bounds.x || coords.y >= max_bounds.y)
    {
        // out of bounds (e.g. out of the image bounds OR out of the desired region due to workgroup size)
        return;
    }

    // get current stroke overlay
    float value = imageLoad(stroke_overlay, coords).r;
    vec2 pixel_center = vec2(coords) + .5f; // center of the pixel, used for calculations
    
    uint stroke_count = batch.stroke_count;
    
    for (uint i = 0; i < stroke_count; ++i)
    {
        // nearest point on line, i.e. solve min(||C - P||) with p within A, B.
        // project C onto the line passing through A and B and clamp the projected point (P) to the segment range
        // the distance between C and P is the shortest
        StrokeSegment segm = segments[i];
        vec2 ba = segm.b.pos - segm.a.pos;
        vec2 ca = pixel_center - segm.a.pos;
        float segm_len_sq = dot(ba, ba); // segment squared length
        float t = abs(segm_len_sq) < EPSILON ? 0.f : dot(ca, ba) / segm_len_sq; // time on line passing by A and B, wrt point A
        t = clamp(t, 0.f, 1.f);
        vec2 p = segm.a.pos + t * ba;
        
        vec2 cp = pixel_center - p;
        float dist_sq = dot(cp, cp);
        
        float w = mix(segm.a.strength, segm.b.strength, t);
        float radius = get_radius(brush.radius, w, brush.size_pressure);
        float outer = radius + .5f;
        if (dist_sq < outer * outer)
        {
            // interpolate the strength at time t across the segment
            float opacity = get_opacity(brush.opacity, w, brush.opacity_pressure);
#if DEBUG_BRUSH_NO_AA
            // simple coverage: 1 inside, 0 outside
            float coverage = step(dist_sq, radius * radius);
#else
            // AA
            // fractional coverage: at r: 0.5, at r-0.5: 1, r + 0.5: 0
            float coverage = clamp(radius + .5f - sqrt(dist_sq), 0.f, 1.f);
#endif // DEBUG_BRUSH_NO_AA
            value = max(value, opacity * coverage); // for a classic brush, get the highest value for accumulation
        }
    }
    
    // update the stroke overlay texture
    imageStore(stroke_overlay, coords, vec4(value));
    
}
