#ifndef CALICO_RD_CONTEXT_H
#define CALICO_RD_CONTEXT_H
#include "calico/gpu_resources.h"
#include "calico/godot_types.h"
#include "calico/lambda_callable.h"
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>


#define INVALID_SET ~(0U)

namespace calico
{

template <typename F>
void render_thread_dispatch(F&& fn) { godot::RenderingServer::get_singleton()->call_on_render_thread(callable_lambda(std::forward<F>(fn))); }


// the painter passes all contain a single pipeline, so put all config here
struct DrawPassParams
{
    RID framebuffer = RID();
    BitField<RenderingDevice::DrawFlags> flags = 0;
    float depth_clear_color = 0.f; // reverse-z
    PackedColorArray clear_colors = {};

    PackedByteArray push_constants = {};
    const GpuMesh* mesh = nullptr; // if nullptr, draw a fullscreen quad. Otherwise, draw the mesh
};

struct ComputePassParams
{
    PackedByteArray push_constants = {};
    uint32_t group_size_x = 1;
    uint32_t group_size_y = 1;
    uint32_t group_size_z = 1;
};

struct Pass
{
    Pipeline pso;
    RID uset;
	uint32_t set_idx;
    String name; // for debug
};

struct RDContext
{
    RenderingDevice* rd = nullptr;


    void free_rid(RID& res)
    {
        if (res.is_valid())
        {
            rd->free_rid(res);
        }
        res = RID{};
    }
    void buffer_destroy(RID& res) { free_rid(res); }
    

    void texture_destroy(RID& res)
    {
        if (rd->texture_is_valid(res))
        {
            rd->free_rid(res);
        }
        res = RID{};
    }
    void sampler_destroy(RID& res) { free_rid(res); }
    
    void framebuffer_destroy(RID& res)
    {
        if (rd->framebuffer_is_valid(res))
        {
            rd->free_rid(res);
        }
        res = RID{};
    }
    void uniform_set_destroy(RID& res)
    {
        if (rd->uniform_set_is_valid(res))
        {
            rd->free_rid(res);
        }
        res = RID{};
    }
    // create the uniform set and set it into the o_set variable. If o_set stores a valid set, destroy it
    bool uniform_set_create(TypedArray<Ref<RDUniform>> uniforms, RID shader, uint32_t set_idx, RID& o_set, const String* res_name = nullptr);
    RID create_texture2d(RenderingDevice::DataFormat fmt, Vector2i size, BitField<RenderingDevice::TextureUsageBits> usage, const String* res_name = nullptr);
    int64_t framebuffer_fmt_create(const AttachmentInfo* attachments, const std::size_t count);
    Pipeline render_pipeline_create(const RenderPipelineCreateInfo& info);
    Pipeline compute_pipeline_create(Ref<RDShaderSPIRV> spv);
    void pipeline_destroy(Pipeline& pipeline)
    {
        free_rid(pipeline.pipeline);
        free_rid(pipeline.shader);
    }
    void draw_pass(Pass& pass, const DrawPassParams& draw_params);
    void compute_pass(Pass& pass, const ComputePassParams& compute_params);
};

}


#define RENDER_THREAD_DISPATCH ::calico::render_thread_dispatch


#endif // CALICO_RD_CONTEXT_H
