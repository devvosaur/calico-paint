#include "calico/rd_context.h"
#include <godot_cpp/classes/rd_pipeline_multisample_state.hpp>
#include <godot_cpp/classes/rd_pipeline_rasterization_state.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state_attachment.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state.hpp>
#include <godot_cpp/classes/rd_pipeline_depth_stencil_state.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_attachment_format.hpp>

using namespace godot;

namespace calico
{

bool RDContext::uniform_set_create(TypedArray<Ref<RDUniform>> uniforms, RID shader, uint32_t set_idx, RID& o_set, const String* res_name /*= nullptr*/)
{
	uniform_set_destroy(o_set);
	ERR_FAIL_COND_V(!shader.is_valid(), false);
	o_set = rd->uniform_set_create(uniforms, shader, set_idx);
	ERR_FAIL_COND_V(!rd->uniform_set_is_valid(o_set), false);
	if (res_name)
	{
		rd->set_resource_name(o_set, *res_name);
	}
	return true;
}

RID RDContext::create_texture2d(RenderingDevice::DataFormat fmt, Vector2i size, BitField<RenderingDevice::TextureUsageBits> usage, const String* res_name /*= nullptr*/)
{
	ERR_FAIL_COND_V(size.x <= 0 || size.y <= 0, RID{});
		
	bool supported = rd->texture_is_format_supported_for_usage(fmt, usage);
	ERR_FAIL_COND_V_MSG(!supported, RID{}, vformat("texture format does not support usage %d", usage));

	// generate texture data
	Ref<RDTextureFormat> data = memnew(RDTextureFormat);
	data->set_depth(1);
	data->set_array_layers(1);
	data->set_mipmaps(1);
	data->set_width(size.x);
	data->set_height(size.y);
	data->set_format(fmt);
	data->set_is_discardable(false);
	data->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
	data->set_usage_bits(usage);
	RID res = rd->texture_create(data, memnew(RDTextureView));
	if (rd->texture_is_valid(res) && res_name)
	{
		rd->set_resource_name(res, *res_name);
	}
	return res;
}


void RDContext::draw_pass(Pass& pass, const DrawPassParams& draw_params)
{
	rd->draw_command_begin_label(pass.name, Color{ 1.f, 1.f, 1.f, 1.f });
	int64_t list = rd->draw_list_begin(draw_params.framebuffer, draw_params.flags, draw_params.clear_colors, draw_params.depth_clear_color);
	rd->draw_list_bind_render_pipeline(list, pass.pso.pipeline);
	if (pass.set_idx != INVALID_SET)
	{
		rd->draw_list_bind_uniform_set(list, pass.uset, pass.set_idx);
	}
	if (!draw_params.push_constants.is_empty())
	{
		rd->draw_list_set_push_constant(list, draw_params.push_constants, (uint32_t)draw_params.push_constants.size());
	}
	if (draw_params.mesh)
	{
		rd->draw_list_bind_vertex_array(list, draw_params.mesh->vertex_array);
		rd->draw_list_bind_index_array(list, draw_params.mesh->index_array);
		rd->draw_list_draw(list, true, 1);
	}
	else
	{
		rd->draw_list_draw(list, false, 1, 6); // six vertices for a single quad
	}
	rd->draw_list_end();
	rd->draw_command_end_label();
}
void RDContext::compute_pass(Pass& pass, const ComputePassParams& compute_params)
{
	rd->draw_command_begin_label(pass.name, Color{ 1.f, 1.f, 1.f, 1.f });
	int64_t list = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(list, pass.pso.pipeline);
	if (pass.set_idx != INVALID_SET)
	{
		rd->compute_list_bind_uniform_set(list, pass.uset, pass.set_idx);
	}
	if (!compute_params.push_constants.is_empty())
	{
		rd->compute_list_set_push_constant(list, compute_params.push_constants, (uint32_t)compute_params.push_constants.size());
	}
	rd->compute_list_dispatch(list, compute_params.group_size_x, compute_params.group_size_y, compute_params.group_size_z);
	rd->compute_list_end();
	rd->draw_command_end_label();
}


int64_t RDContext::framebuffer_fmt_create(const AttachmentInfo * attachments, const std::size_t count)
{
	if (!attachments || count == 0)
	{
		return -1;
	}

	TypedArray<Ref<RDAttachmentFormat>> data;
	for (std::size_t i = 0; i < count; ++i)
	{
		const AttachmentInfo& info = attachments[i];
		Ref<RDAttachmentFormat> item = memnew(RDAttachmentFormat);
		item->set_format(info.fmt);
		item->set_samples(info.samples);
		item->set_usage_flags((uint32_t)info.usage);
		data.push_back(item);
	}
	return rd->framebuffer_format_create(data);
}

Pipeline RDContext::render_pipeline_create(const RenderPipelineCreateInfo &info)
{
	ERR_FAIL_COND_V(info.spv.is_null() || !info.spv.is_valid(), Pipeline{});
	RID shader = rd->shader_create_from_spirv(info.spv);
	ERR_FAIL_COND_V(!shader.is_valid(), Pipeline{});
	ERR_FAIL_COND_V_MSG(info.depth_write && !info.depth_test, Pipeline{}, "depth write only works when depth test is also true");
	Ref<RDPipelineMultisampleState> ms_state = memnew(RDPipelineMultisampleState);
	ms_state->set_sample_count(info.samples);
	Ref<RDPipelineRasterizationState> raster_state = memnew(RDPipelineRasterizationState);
	raster_state->set_cull_mode(info.cull_mode);
	raster_state->set_front_face(RenderingDevice::POLYGON_FRONT_FACE_COUNTER_CLOCKWISE);
	raster_state->set_wireframe(false);
	Ref<RDPipelineDepthStencilState> ds_state = memnew(RDPipelineDepthStencilState);
	ds_state->set_enable_depth_test(info.depth_test);
	ds_state->set_enable_depth_write(info.depth_write);
	ds_state->set_enable_stencil(false);
	ds_state->set_depth_compare_operator(RenderingDevice::COMPARE_OP_GREATER);
	Ref<RDPipelineColorBlendState> blend_state = memnew(RDPipelineColorBlendState);
	blend_state->set_enable_logic_op(false);
	TypedArray<Ref<RDPipelineColorBlendStateAttachment>> blend_attachments{};
	for (uint16_t i = 0; i < info.color_attachment_count; ++i)
	{
		Ref<RDPipelineColorBlendStateAttachment> color_blend = memnew(RDPipelineColorBlendStateAttachment);
		color_blend->set_enable_blend(false);
		blend_attachments.push_back(color_blend);
	}
	blend_state->set_attachments(blend_attachments);
	RID pipeline = rd->render_pipeline_create(shader, info.framebuffer_fmt, info.vertex_fmt, info.primitive_type, raster_state, ms_state, ds_state, blend_state);
	if (!pipeline.is_valid())
	{
		rd->free_rid(shader);
		ERR_FAIL_V_MSG(Pipeline{}, "failed to create render pipeline");
	}
	return Pipeline{ .shader = shader, .pipeline = pipeline };
}

Pipeline RDContext::compute_pipeline_create(Ref<RDShaderSPIRV> spv)
{
	ERR_FAIL_COND_V(spv.is_null(), Pipeline{});
	Pipeline result;
	result.shader = rd->shader_create_from_spirv(spv);
	ERR_FAIL_COND_V(!result.shader.is_valid(), Pipeline{});
	result.pipeline = rd->compute_pipeline_create(result.shader);
	ERR_FAIL_COND_V(!rd->compute_pipeline_is_valid(result.pipeline), Pipeline{});
	return result;
}


}
