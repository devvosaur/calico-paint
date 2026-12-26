#[compute]
#version 450

#include "res://addons/calico_paint/shaders/rd/shader_data_model"
#include "res://addons/calico_paint/shaders/rd/shader_structs" 
#include "res://addons/calico_paint/shaders/rd/shader_defs"

layout(local_size_x=BUILD_DILATION_MAP_DIM_X, local_size_y=BUILD_DILATION_MAP_DIM_Y, local_size_z=1) in;

layout(set=SET_ID, binding=BIND_UV_ISLAND_MASK_IMG, UV_ISLAND_MASK_FMT) readonly uniform image2D uv_island_mask;
layout(set=SET_ID, binding=BIND_UV_DILATION_MAP_IMG, UV_DILATION_MAP_FMT) uniform iimage2D uv_dilation_map;


layout(push_constant, std430) uniform PushConstants
{
    DilationMapInfo info;
};

bool within_bounds(ivec2 coords, ivec2 sz)
{
    //same as (coords.x >= 0 && coords.y >= 0) && (coords.x < sz.x && coords.y < sz.y);
    return all(greaterThanEqual(coords, ivec2(0))) && all(lessThan(coords, sz));
}

void main()
{
    ivec2 coords = ivec2(gl_GlobalInvocationID.xy);
    ivec2 img_sz = ivec2(imageSize(uv_island_mask));
    // assume that uv_dilation_map shares the same size
    if (!within_bounds(coords, img_sz))
    {
        return;
    }
    

    int radius =  min(int(info.dilation_radius), MAX_OFFSET_I8);

    float best_dist_sq = 2. * radius * radius + 1.f;
    ivec2 best_offset = ivec2(INVALID_OFFSET_I8, INVALID_OFFSET_I8);
    
    // kernel size = 2 radius + 1, so the range is [-radius, radius + 1), or [-radius, radius]
    for (int i = -radius; i <= radius; ++i)
    {
        for (int j = -radius; j <= radius; ++j)
        {
            ivec2 delta = ivec2(i, j);
            ivec2 p = coords + delta;
            if (!within_bounds(p, img_sz))
            {
                continue;
            }

            bool mask = imageLoad(uv_island_mask, p).r >= 0.5f;
            if (!mask)
            {
                // not in a UV island
                continue;
            }
            float dist_sq = dot(delta, delta);
            if (dist_sq < best_dist_sq)
            {
                best_offset = delta;
                best_dist_sq = dist_sq;
            }
        }
    }

    imageStore(uv_dilation_map, coords, ivec4(best_offset, 0, 0));

}