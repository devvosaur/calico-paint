#[vertex]
#version 450
#include "res://addons/calico_paint/shaders/rd/shader_data_model"
#include "res://addons/calico_paint/shaders/rd/shader_structs"

layout(set=SET_ID, binding=BIND_SCENE, std430) readonly buffer SceneBuffer
{
    Scene scene;
};


layout(location=VERT_ATTR_POSITION) in vec3 position;
layout(location=VERT_ATTR_NORMAL) in vec3 normal;
layout(location=VERT_ATTR_UV) in vec2 uv;


layout(location=0) out vec4 clip_coords; // coords in clip space (of the workspace)
layout(location=1) out vec3 view_pos; // position in view space (of the workspace)
layout(location=2) out vec3 view_normal; // normals in view space (of the workspace)


void main()
{
    mat4 model_view = scene.view * scene.model;
    vec4 v = model_view * vec4(position, 1.f);
    view_pos = v.xyz;
    clip_coords = scene.projection * v;
    view_normal = normalize(mat3(model_view) * normal);
    
    gl_Position = vec4(uv * 2.f - 1.f, 0.f, 1.f);
}

#[fragment]
#version 450
#extension GL_EXT_samplerless_texture_functions : require // required for textureSize and texelFetch directly from textureNd instead of passing through a sampler
#include "res://addons/calico_paint/shaders/rd/shader_data_model"
#include "res://addons/calico_paint/shaders/rd/shader_structs"

#define GRAZING_SURFACE_THERSHOLD 1e-2f
// 1.5e-1f
#define REL_DEPTH_BIAS 2e-4f

layout(set=SET_ID, binding=BIND_LIN_SAMPLER) uniform sampler lin_sampler;

layout(set=SET_ID, binding=BIND_DEPTH_TEX) uniform texture2D depth_texture;
layout(set=SET_ID, binding=BIND_STROKE_OVERLAY_TEX) uniform texture2D stroke_overlay;

layout(location=0) in vec4 clip_coords; // coords in clip space
layout(location=1) in vec3 view_pos; // vertex position in view space
layout(location=2) in vec3 view_normal; // normals in view space

layout(location=0) out vec4 uv_color;

void main()
{
    vec3 normal_vs = normalize(view_normal); // normals in view space, normalized
    vec3 to_eye = normalize(-view_pos); // in viewspace the camera is at vec3(0.f), so normalize(-view_pos) is the direction that goes from the point to the camera
    if (dot(normal_vs, to_eye) < GRAZING_SURFACE_THERSHOLD) 
    {
        // the back of the face is facing the camera: do not draw on this
        discard;
    }
    
    if (clip_coords.w <= 0.f)
    {
        // behind (or on) the camera plane
        discard;
    }
    
    vec3 ndc = clip_coords.xyz / clip_coords.w;
    bool outside_workspace_area = any(greaterThan(abs(ndc.xy), vec2(1.f)));
    bool outside_depth_range = ndc.z < 0.f || ndc.z > 1.f;
    // we use the REVERSE-Z approach. z = 1 on the NEAR PLANE and z = 0 on the far plane
    if (outside_workspace_area || outside_depth_range) 
    {
        // outside the workspace draw region OR either before the near plane ( >1 ) or after the far plane ( < 0)
        discard;
    }

    vec2 workspace_uv = ndc.xy * .5f + .5f;
    ivec2 depth_size = textureSize(depth_texture, 0);
    ivec2 workspace_coords = clamp(ivec2(vec2(depth_size) * workspace_uv), ivec2(0), depth_size - 1); // do not exceed depth_size - 1 (i.e. the last available coordinate on x and y)
    vec4 d = textureGather(sampler2D(depth_texture, lin_sampler), workspace_uv, 0);
    float depth = min(min(d.x, d.y), min(d.z, d.w));
    //float depth = texelFetch(depth_texture, workspace_coords, 0).r;
    if (ndc.z < depth * (1.f - REL_DEPTH_BIAS))
    {
        // reverse Z: ndc.z < depth means that there is a vertex occupying this texel that is closer to the near plane than ndc.z
        discard;
    }

    // ok write
    uv_color = vec4(textureLod(sampler2D(stroke_overlay, lin_sampler), workspace_uv, 0).r);
}