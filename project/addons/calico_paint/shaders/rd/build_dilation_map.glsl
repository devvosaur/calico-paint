#[compute]
#version 450

#include "res://addons/calico_paint/shaders/rd/shader_data_model"
#include "res://addons/calico_paint/shaders/rd/shader_structs" 
#include "res://addons/calico_paint/shaders/rd/shader_defs"

layout(local_size_x=BUILD_DILATION_MAP_DIM_X, local_size_y=BUILD_DILATION_MAP_DIM_Y, local_size_z=1) in;

layout(set=SET_ID, binding=BIND_UV_ISLAND_MASK_IMG, UV_ISLAND_MASK_FMT) readonly uniform image2D uv_island_mask;
layout(set=SET_ID, binding=BIND_UV_DILATION_MAP_ROW_OFFSET_IMG, UV_DILATION_MAP_ROW_OFFSET_FMT) uniform iimage2D uv_island_row_offset; 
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


bool is_island(ivec2 coords)
{
    return imageLoad(uv_island_mask, coords).r >= 0.5f;
}


void row_pass(ivec2 coords, ivec2 sz)
{
    int best = INVALID_OFFSET_I8;
    if (is_island(coords))
    {
        best = 0; // this texel is within the island
    }
    else
    {
        int radius = min(int(info.dilation_radius), MAX_OFFSET_I8);
        // do not re-test 0: we already know it is not on an island
        for (int d = 1; d <= radius; ++d)
        {
            ivec2 right = coords + ivec2(d, 0);
            ivec2 left = coords + ivec2(-d, 0);
            if (within_bounds(right, sz) && is_island(right)) // test at positive offset
            {
                best = d;
            }
            else if (within_bounds(left, sz) && is_island(left)) // test at negative offset
            {
                best = -d;
            }

            if (best != INVALID_OFFSET_I8)
            {
                // this is the smallest distance. No need to continue iterating since d increases at the next iteration
                break;
            }
        }
    }
    imageStore(uv_island_row_offset, coords, ivec4(best));
}

void col_pass(ivec2 coords, ivec2 sz)
{
    ivec2 best_offset = ivec2(INVALID_OFFSET_I8);
    if (is_island(coords))
    {
        best_offset = ivec2(0);
    }
    else
    {
        int radius = min(int(info.dilation_radius), MAX_OFFSET_I8);

        int best_dist_sq = 2 * radius * radius + 1;
    
        // kernel size = 2 radius + 1, so the range is [-radius, radius + 1), or [-radius, radius]
        const int r_sign[2] = {-1, 1};
        for (int j = 0; j <= radius; ++j)
        {
            for (int sign_idx = 0; sign_idx < 2; ++sign_idx)
            {
                int s = r_sign[sign_idx];
                int dy = j * s;
                ivec2 p = coords + ivec2(0, dy);
                if (!within_bounds(p, sz))
                {
                    continue;
                }

                int dx = imageLoad(uv_island_row_offset, p).r;
                if (dx == INVALID_OFFSET_I8)
                {
                    // the island is too far away on this row
                    continue;
                }

                int dist_sq = dx * dx + dy * dy;
                if (dist_sq < best_dist_sq)
                {
                    best_offset = ivec2(dx, dy);
                    best_dist_sq = dist_sq;
                }
            }
        }
    }
    imageStore(uv_dilation_map, coords, ivec4(best_offset, 0, 0));
}


void main()
{
    ivec2 coords = ivec2(gl_GlobalInvocationID.xy);
    ivec2 img_sz = ivec2(imageSize(uv_island_mask));
    // assume that all images share the same size
    if (!within_bounds(coords, img_sz))
    {
        return;
    }
    

    switch(info.pass_idx)
    {
    case DILATION_MAP_PASS_ROWS:
    {
        row_pass(coords, img_sz);
        break;
    }
    case DILATION_MAP_PASS_COLS:
    {
        col_pass(coords, img_sz);
        break;
    }
    }

}