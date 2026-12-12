#include "calico/calico_painter.h"
#include <godot_cpp/classes/rd_vertex_attribute.hpp>
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_attachment_format.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rd_shader_file.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/rd_pipeline_multisample_state.hpp>
#include <godot_cpp/classes/rd_pipeline_rasterization_state.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state_attachment.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state.hpp>
#include <godot_cpp/classes/rd_pipeline_depth_stencil_state.hpp>
#include <godot_cpp/core/math.hpp>
#include "calico/calico_brush.h"
#include "shader_data_model"

using namespace godot;

namespace calico
{

constexpr RenderingDevice::DataFormat DEPTH_FORMAT = RenderingDevice::DATA_FORMAT_D32_SFLOAT;
static const BitField<RenderingDevice::TextureUsageBits> DEPTH_USAGE = RenderingDevice::TEXTURE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT;
constexpr RenderingDevice::DataFormat STROKE_FORMAT = RenderingDevice::DATA_FORMAT_R16_UNORM;
static const BitField<RenderingDevice::TextureUsageBits> STROKE_STAMP_USAGE = RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT;
constexpr RenderingDevice::TextureSamples SAMPLE_COUNT = RenderingDevice::TEXTURE_SAMPLES_1;
static constexpr uint32_t GPU_STROKE_BUFFER_SIZE = 1 << 18; // 256kB

CalicoPainter::CalicoPainter()
	: rd{ nullptr }
	, vertex_fmt{ -1 }
	, framebuffers{}
	, mesh{}
	, lin_sampler{ }
	, uv_space_size{ 0, 0 }
	, workspace_size{ 0, 0 }
	, depth_texture{ }
	, stroke_overlay_texture{ }
	, stroke_uv_texture{ }
	, target_texture{ }
	, work_texture{ }
	, resource_mutex{ }
	, scene{ }
	, brush{ }
	, stroke_batch{ }
	, strokes{ }
	, scene_buf_dirty{ false }
	, brush_buf_dirty{ false }
	, scene_buffer{ }
	, brush_buffer{ }
	, stroke_buffer{ }
	, scene_set{ }
	, brush_set{ }
	, acc_stroke_set{ }
	, pending_work{ false }
	, initialized{ false }
{
	
}

CalicoPainter::~CalicoPainter()
{
	ERR_FAIL_COND_MSG(!can_delete_safely(), "painter was not correctly shutdown. There might be some memory leaks.");
}

void CalicoPainter::initialize()
{
	render_thread_dispatch(&CalicoPainter::_rt_init);
	set_model_matrix(Transform3D{});
	set_camera_data(Transform3D{}, Projection{});
}

void CalicoPainter::render_thread_dispatch(Callable cb)
{
	ERR_FAIL_COND(!cb.is_valid());
	RenderingServer* rs = RenderingServer::get_singleton();
	ERR_FAIL_NULL_MSG(rs, "missing rendering server");
	rs->call_on_render_thread(cb);
}

void CalicoPainter::_rt_init()
{
	ResourceLoader* loader = ResourceLoader::get_singleton();
	ERR_FAIL_NULL(loader);
	
	RenderingServer* rs = RenderingServer::get_singleton();
	rd = rs ? rs->get_rendering_device() : nullptr;
	ERR_FAIL_NULL_MSG(rd, "missing rendering device");

	{
		bool supported = rd->texture_is_format_supported_for_usage(DEPTH_FORMAT, DEPTH_USAGE);
		ERR_FAIL_COND_MSG(!supported, vformat("depth format %d - depth and/or sampling is not supported", DEPTH_FORMAT));

		supported = rd->sampler_is_format_supported_for_filter(DEPTH_FORMAT, RenderingDevice::SAMPLER_FILTER_NEAREST);
		ERR_FAIL_COND_MSG(!supported, vformat("nearest sampler is not supported with the required depth format %d", DEPTH_FORMAT));
		supported = rd->texture_is_format_supported_for_usage(STROKE_FORMAT, RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT);
		ERR_FAIL_COND_MSG(!supported, vformat("stroke format %d must be usable for both storage and sampling", STROKE_FORMAT));
		supported = rd->sampler_is_format_supported_for_filter(STROKE_FORMAT, RenderingDevice::SAMPLER_FILTER_LINEAR);
		ERR_FAIL_COND_MSG(!supported, vformat("linear sampler is not supported for stroke format %d", STROKE_FORMAT));
	}

	{
		// create framebuffer formats
		AttachmentInfo a_info{ .fmt = DEPTH_FORMAT , .samples = SAMPLE_COUNT, .usage = DEPTH_USAGE };
		framebuffers[FB_DEPTH].fmt = _rt_create_fb_fmt(&a_info, 1);
		ERR_FAIL_COND(framebuffers[FB_DEPTH].fmt < 0);
		a_info = AttachmentInfo{ .fmt = STROKE_FORMAT, .samples = SAMPLE_COUNT, .usage = STROKE_STAMP_USAGE };
		framebuffers[FB_STAMP].fmt = _rt_create_fb_fmt(&a_info, 1);
		ERR_FAIL_COND(framebuffers[FB_STAMP].fmt < 0);
		
	}
	
	{
		// create sampler
		Ref<RDSamplerState> sampler_state = memnew(RDSamplerState);
		constexpr RenderingDevice::SamplerFilter filter = RenderingDevice::SAMPLER_FILTER_LINEAR;
		sampler_state->set_mag_filter(filter);
		sampler_state->set_min_filter(filter);
		sampler_state->set_mip_filter(filter);
		sampler_state->set_repeat_u(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
		sampler_state->set_repeat_v(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
		sampler_state->set_repeat_w(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
		lin_sampler = rd->sampler_create(sampler_state);
		ERR_FAIL_COND(!lin_sampler.is_valid());
	}
	
	{
		// set vertex format
		TypedArray<Ref<RDVertexAttribute>> vertex_attributes;

		auto add_vert_attr = [&vertex_attributes](uint32_t i_loc, uint32_t i_binding, uint32_t i_offset, RenderingDevice::DataFormat i_fmt, uint32_t i_stride, RenderingDevice::VertexFrequency i_freq) -> void
			{
				Ref<RDVertexAttribute> attrib = memnew(RDVertexAttribute);
				attrib->set_location(i_loc);
				attrib->set_binding(i_binding);
				attrib->set_offset(i_offset);
				attrib->set_format(i_fmt);
				attrib->set_stride(i_stride);
				attrib->set_frequency(i_freq);
				vertex_attributes.push_back(attrib);
			};

		// vertices
		add_vert_attr(0, 0, 0, RenderingDevice::DATA_FORMAT_R32G32B32_SFLOAT, 12, RenderingDevice::VERTEX_FREQUENCY_VERTEX);
		// normals
		add_vert_attr(1, 1, 0, RenderingDevice::DATA_FORMAT_R32G32B32_SFLOAT, 12, RenderingDevice::VERTEX_FREQUENCY_VERTEX);
		// uvs
		add_vert_attr(2, 2, 0, RenderingDevice::DATA_FORMAT_R32G32_SFLOAT, 8, RenderingDevice::VERTEX_FREQUENCY_VERTEX);

		vertex_fmt = rd->vertex_format_create(vertex_attributes);
	}
	
	{
		// load depth
		Ref<RDShaderFile> sh_file = loader->load(gpu::get_shader_path("workspace_depth"));
		ERR_FAIL_COND(sh_file.is_null());
		depth_prepass = _rt_render_pipeline_create(RenderPipelineCreateInfo{
			.spv = sh_file->get_spirv(),
			.framebuffer_fmt = framebuffers[FB_DEPTH].fmt,
			.vertex_fmt = vertex_fmt,
			.samples = RenderingDevice::TEXTURE_SAMPLES_1,
			.cull_mode = RenderingDevice::POLYGON_CULL_BACK,
			.primitive_type = RenderingDevice::RENDER_PRIMITIVE_TRIANGLES,
			.depth_test = true,
			.depth_write = true
		});
		ERR_FAIL_COND(!depth_prepass.is_valid());
	}

	{
		// load workspace_accumulate
		Ref<RDShaderFile> sh_file = loader->load(gpu::get_shader_path("workspace_accumulate"));
		ERR_FAIL_COND(sh_file.is_null());
		workspace_accumulate = _rt_compute_pipeline_create(sh_file->get_spirv());
		ERR_FAIL_COND(!workspace_accumulate.is_valid());
	}
	
	
	{
		// create buffers
		scene_buffer = rd->storage_buffer_create(sizeof(gpu::Scene));
		brush_buffer = rd->storage_buffer_create(sizeof(gpu::Brush));
		stroke_buffer = rd->storage_buffer_create(GPU_STROKE_BUFFER_SIZE);
		ERR_FAIL_COND(!scene_buffer.is_valid() || !brush_buffer.is_valid() || !stroke_buffer.is_valid());
	}
	
	{
		// create sets that do not need re-creation
		Ref<RDUniform> sb_uniform = memnew(RDUniform);
		sb_uniform->set_binding(BIND_WORLD_SCENE);
		sb_uniform->set_uniform_type(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER);
		sb_uniform->add_id(scene_buffer);
		Ref<RDUniform> lin_sampler_uniform = memnew(RDUniform);
		lin_sampler_uniform->set_binding(BIND_WORLD_LIN_SAMPLER);
		lin_sampler_uniform->set_uniform_type(RenderingDevice::UNIFORM_TYPE_SAMPLER);
		lin_sampler_uniform->add_id(lin_sampler);
		
		scene_set = rd->uniform_set_create({ sb_uniform, lin_sampler_uniform }, depth_prepass.pipeline.shader, SET_WORLD);
		ERR_FAIL_COND(!rd->uniform_set_is_valid(scene_set));
		

		// brush
		Ref<RDUniform> brush_uniform = memnew(RDUniform);
		brush_uniform->set_binding(BIND_BRUSH_DATA);
		brush_uniform->set_uniform_type(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER);
		brush_uniform->add_id(brush_buffer);
		brush_set = rd->uniform_set_create({ brush_uniform }, workspace_accumulate.shader, SET_BRUSH);
		ERR_FAIL_COND(!rd->uniform_set_is_valid(brush_set));
	}
	
	initialized.store(true, std::memory_order_release);
}

void CalicoPainter::_rt_shutdown()
{
	if (!is_ready())
	{
		return;
	}
	_rt_destroy_mesh();
	for (unsigned int i = 0; i < FB_COUNT; ++i)
	{
		_rt_destroy_fb(i);
	}


	_rt_destroy_texture(depth_texture);
	_rt_destroy_texture(stroke_overlay_texture);
	_rt_destroy_texture(work_texture);
	_rt_destroy_texture(stroke_uv_texture);
	target_texture = RID{}; // target texture is not owned
	rd->free_rid(lin_sampler);
	lin_sampler = RID{};

	// destroy sets
	_rt_destroy_set(scene_set);
	_rt_destroy_set(brush_set);
	_rt_destroy_set(acc_stroke_set);

	// destroy (owned) buffers
	rd->free_rid(scene_buffer);
	scene_buffer = RID{};
	rd->free_rid(brush_buffer);
	brush_buffer = RID{};
	rd->free_rid(stroke_buffer);
	stroke_buffer = RID{};

	// destroy pipelines
	_rt_destroy_pipeline(depth_prepass.pipeline);
	_rt_destroy_pipeline(workspace_accumulate);
	
	workspace_size = uv_space_size = Vector2i{ 0, 0 };
	
	rd = nullptr;
	pending_work.store(false, std::memory_order_release);
	initialized.store(false, std::memory_order_release);
}


void CalicoPainter::set_mesh(Ref<ArrayMesh> i_mesh, int32_t i_surface /*= 0*/)
{
	if (i_mesh.is_null())
	{
		render_thread_dispatch(&CalicoPainter::_rt_destroy_mesh);
		return;
	}

	ERR_FAIL_COND_MSG(i_surface < 0 || i_surface >= i_mesh->get_surface_count(), "surface id is not valid");
	ERR_FAIL_COND_MSG(i_mesh->surface_get_primitive_type(i_surface) != Mesh::PRIMITIVE_TRIANGLES, "mesh must be a triangle mesh");

	BitField<ArrayMesh::ArrayFormat> array_fmt = i_mesh->surface_get_format(i_surface);
	const BitField<ArrayMesh::ArrayFormat> desired_attribs = ArrayMesh::ARRAY_FORMAT_VERTEX
		| ArrayMesh::ARRAY_FORMAT_NORMAL 
		| ArrayMesh::ARRAY_FORMAT_TEX_UV 
		| ArrayMesh::ARRAY_FORMAT_INDEX
	;
	ERR_FAIL_COND_MSG(
		(array_fmt & desired_attribs) != desired_attribs,
		"mesh must have vertices, normals, uv and index"
	);

	Array mesh_data = i_mesh->surface_get_arrays(i_surface);

	PackedVector3Array vertices = mesh_data[Mesh::ARRAY_VERTEX];
	PackedVector3Array normals = mesh_data[Mesh::ARRAY_NORMAL];
	PackedVector2Array uvs = mesh_data[Mesh::ARRAY_TEX_UV];
	PackedInt32Array indices = mesh_data[Mesh::ARRAY_INDEX];
	render_thread_dispatch(&CalicoPainter::_rt_set_mesh, vertices, normals, uvs, indices);
}

void CalicoPainter::_rt_destroy_pipeline(Pipeline& src)
{
	if (src.pipeline.is_valid())
	{
		rd->free_rid(src.pipeline);
	}
	if (src.shader.is_valid())
	{
		rd->free_rid(src.shader);
	}
	src = {};
}

void CalicoPainter::_rt_destroy_set(RID& set)
{
	if (rd->uniform_set_is_valid(set))
	{
		rd->free_rid(set);
	}
	set = RID{};
}

void CalicoPainter::set_target_texture(Ref<Texture2D> i_target)
{
	RID texture = RID{};

	if (!i_target.is_null())
	{
		texture = i_target->get_rid();
	}

	render_thread_dispatch(&CalicoPainter::_rt_set_target_texture, texture);
}

void CalicoPainter::shutdown()
{
	render_thread_dispatch(&CalicoPainter::_rt_shutdown);
}

void CalicoPainter::set_workspace_size(Vector2i i_size)
{
	render_thread_dispatch(&CalicoPainter::_rt_set_workspace_size, i_size);
}


void CalicoPainter::_rt_destroy_mesh()
{
	if (!mesh.is_valid())
	{
		return;
	}

	rd->free_rid(mesh.index_array);
	rd->free_rid(mesh.vertex_array);
	rd->free_rid(mesh.index_buffer);
	for (RID buf : mesh.vertex_buffers)
	{
		rd->free_rid(buf);
	}
	mesh = {};
}

void CalicoPainter::_rt_set_target_texture(RID i_rs_texture)
{
	ERR_FAIL_COND(!is_ready());
	
	ERR_FAIL_COND_MSG(has_pending_work(), "pending work on current target texture");
	
	RID tmp_target = RID{};
	if (i_rs_texture.is_valid())
	{
		RenderingServer* rs = RenderingServer::get_singleton();
		ERR_FAIL_NULL(rs);
		tmp_target = rs->texture_get_rd_texture(i_rs_texture);
	}

	if (tmp_target == target_texture)
	{
		// same texture. Do nothing
		return;
	}

	target_texture = RID{};

	_rt_destroy_fb(FB_STAMP);
	_rt_destroy_fb(FB_APPLY);

	_rt_destroy_texture(stroke_uv_texture);
	_rt_destroy_texture(work_texture);
	
	if (!rd->texture_is_valid(tmp_target))
	{
		return;
	}
	
	Ref<RDTextureFormat> tex_data = rd->texture_get_format(tmp_target);
	ERR_FAIL_COND(tex_data.is_null());
	ERR_FAIL_COND_MSG(tex_data->get_depth() != 1, "texture must be a 2D non-array texture");
	BitField<RenderingDevice::TextureUsageBits> usage = tex_data->get_usage_bits();
	BitField<RenderingDevice::TextureUsageBits> expected_usage = (RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT);
	ERR_FAIL_COND_MSG((usage & expected_usage) != expected_usage, "target texture must allow copy to and sampling");
	Vector2i size{ (int32_t)tex_data->get_width(), (int32_t)tex_data->get_height() };
	RenderingDevice::DataFormat fmt = tex_data->get_format();

	const BitField<RenderingDevice::TextureUsageBits> work_usage = RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT;

	// FB_APPLY depends on the target texture format
	AttachmentInfo a_info{ .fmt = fmt, .samples = SAMPLE_COUNT, .usage = work_usage };
	framebuffers[FB_APPLY].fmt = _rt_create_fb_fmt(&a_info, 1);
	ERR_FAIL_COND(framebuffers[FB_APPLY].fmt < 0);

	work_texture = _rt_create_texture2d(fmt, size, work_usage);
	ERR_FAIL_COND_MSG(!rd->texture_is_valid(work_texture), "failed to create work texture");
	stroke_uv_texture = _rt_create_texture2d(STROKE_FORMAT, size, STROKE_STAMP_USAGE);
	ERR_FAIL_COND_MSG(!rd->texture_is_valid(stroke_uv_texture), "failed to create stroke uv texture");
	// stroke uv texture should never fail: we validated the format in _rt_init()
	uv_space_size = size;
	target_texture = tmp_target;

	// recreate framebuffers
	// stamp framebuffer: writes onto the stroke uv texture (does not change with target texture format)
	framebuffers[FB_STAMP].framebuffer = rd->framebuffer_create({ stroke_uv_texture }, framebuffers[FB_STAMP].fmt);
	ERR_FAIL_COND(!rd->framebuffer_is_valid(framebuffers[FB_STAMP].framebuffer));
	framebuffers[FB_APPLY].framebuffer = rd->framebuffer_create({ work_texture }, framebuffers[FB_APPLY].fmt);
	ERR_FAIL_COND(!rd->framebuffer_is_valid(framebuffers[FB_APPLY].framebuffer));
	
	{
		std::scoped_lock lk{ resource_mutex };
		scene.uv_space_size.x = uv_space_size.x;
		scene.uv_space_size.y = uv_space_size.y;
		scene_buf_dirty = true;
	}
}

void CalicoPainter::_rt_destroy_texture(RID& src)
{
	if (rd->texture_is_valid(src))
	{
		rd->free_rid(src);
	}
	src = RID{};
}

RID CalicoPainter::_rt_create_texture2d(RenderingDevice::DataFormat fmt, Vector2i size, BitField<RenderingDevice::TextureUsageBits> usage, bool discardable /*= false*/)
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
	data->set_is_discardable(discardable);
	data->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
	data->set_usage_bits(usage);

	return rd->texture_create(data, memnew(RDTextureView));
}

void CalicoPainter::_rt_set_mesh(PackedVector3Array vertices, PackedVector3Array normals, PackedVector2Array uvs, PackedInt32Array indices)
{
	ERR_FAIL_COND(!is_ready());

	_rt_destroy_mesh();

	ERR_FAIL_COND_MSG(vertex_fmt < 0, "vertex format is not valid");

	const uint32_t index_count = (uint32_t)indices.size();
	mesh.index_buffer = rd->index_buffer_create(index_count, RenderingDevice::INDEX_BUFFER_FORMAT_UINT32);
	rd->buffer_update(mesh.index_buffer, 0, (uint32_t)(index_count * sizeof(int32_t)), indices.to_byte_array());
	mesh.index_array = rd->index_array_create(mesh.index_buffer, 0, index_count);
	
	const uint32_t vert_count = (uint32_t)vertices.size();
	constexpr uint32_t vec3_size = (uint32_t)sizeof(Vector3);
	constexpr uint32_t vec2_size = (uint32_t)sizeof(Vector2);
	const uint32_t vec3_buf_bytes = vert_count * vec3_size;
	const uint32_t vec2_buf_bytes = vert_count * vec2_size;
	// vertices
	RID buf = rd->vertex_buffer_create(vec3_buf_bytes);
	rd->buffer_update(buf, 0, vec3_buf_bytes, vertices.to_byte_array());
	mesh.vertex_buffers.push_back(buf);
	// normals
	buf = rd->vertex_buffer_create(vec3_buf_bytes);
	rd->buffer_update(buf, 0, vec3_buf_bytes, normals.to_byte_array());
	mesh.vertex_buffers.push_back(buf);
	// uvs
	buf = rd->vertex_buffer_create(vec2_buf_bytes);
	rd->buffer_update(buf, 0, vec2_buf_bytes, uvs.to_byte_array());
	mesh.vertex_buffers.push_back(buf);
	
	mesh.vertex_array = rd->vertex_array_create(vert_count, vertex_fmt, mesh.vertex_buffers);
	mesh.vertex_fmt = vertex_fmt;
}

void CalicoPainter::_rt_set_workspace_size(Vector2i i_size)
{
	ERR_FAIL_COND(!is_ready());

	if (i_size == workspace_size)
	{
		return;
	}

	ERR_FAIL_COND(i_size.x <= 0 || i_size.y <= 0);
	
	ERR_FAIL_COND_MSG(has_pending_work(), "cannot change workspace size while there is still pending work");
	
	_rt_destroy_fb(FB_DEPTH);
	_rt_destroy_texture(depth_texture);
	_rt_destroy_set(acc_stroke_set);
	_rt_destroy_texture(stroke_overlay_texture);
	workspace_size = i_size;

	depth_texture = _rt_create_texture2d(DEPTH_FORMAT, workspace_size, DEPTH_USAGE, false);
	ERR_FAIL_COND(!rd->texture_is_valid(depth_texture));
	stroke_overlay_texture = _rt_create_texture2d(STROKE_FORMAT, workspace_size, RenderingDevice::TEXTURE_USAGE_STORAGE_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT);
	ERR_FAIL_COND(!rd->texture_is_valid(stroke_overlay_texture));
	// now create FB_DEPTH framebuffer
	framebuffers[FB_DEPTH].framebuffer = rd->framebuffer_create({ depth_texture }, framebuffers[FB_DEPTH].fmt);
	ERR_FAIL_COND(!rd->framebuffer_is_valid(framebuffers[FB_DEPTH].framebuffer));
	
	{
		// create accumulate pass set
		Ref<RDUniform> sb = memnew(RDUniform);
		sb->set_binding(BIND_ACCUMULATE_STROKE_SEGMENTS);
		sb->set_uniform_type(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER);
		sb->add_id(stroke_buffer);
		Ref<RDUniform> img = memnew(RDUniform);
		img->set_binding(BIND_ACCUMULATE_STROKE_OVERLAY);
		img->set_uniform_type(RenderingDevice::UNIFORM_TYPE_IMAGE);
		img->add_id(stroke_overlay_texture);
		acc_stroke_set = rd->uniform_set_create({ sb, img }, workspace_accumulate.shader, SET_PASS);
	}

	{
		std::scoped_lock lk{ resource_mutex };
		scene.workspace_size.x = workspace_size.x;
		scene.workspace_size.y = workspace_size.y;
		scene_buf_dirty = true;
	}
}

void CalicoPainter::_bind_methods()
{
	ClassDB::bind_method(D_METHOD("initialize"), &CalicoPainter::initialize);
	ClassDB::bind_method(D_METHOD("set_mesh", "i_mesh", "i_surface"), &CalicoPainter::set_mesh, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("set_target_texture", "i_target_texture"), &CalicoPainter::set_target_texture);
	ClassDB::bind_method(D_METHOD("is_ready"), &CalicoPainter::is_ready);
	ClassDB::bind_method(D_METHOD("shutdown"), &CalicoPainter::shutdown);
	ClassDB::bind_method(D_METHOD("can_delete_safely"), &CalicoPainter::can_delete_safely);
	ClassDB::bind_method(D_METHOD("set_workspace_size", "i_size"), &CalicoPainter::set_workspace_size);
	ClassDB::bind_method(D_METHOD("cancel"), &CalicoPainter::cancel);
	ClassDB::bind_method(D_METHOD("commit"), &CalicoPainter::commit);
	ClassDB::bind_method(D_METHOD("flush"), &CalicoPainter::flush);
	ClassDB::bind_method(D_METHOD("set_camera_data", "i_camera_transform", "i_projection"), &CalicoPainter::set_camera_data);
	ClassDB::bind_method(D_METHOD("set_model_matrix", "i_model_transform"), &CalicoPainter::set_model_matrix);
	ClassDB::bind_method(D_METHOD("set_brush_data", "i_brush"), &CalicoPainter::set_brush_data);
	ClassDB::bind_method(D_METHOD("push_strokes", "data"), &CalicoPainter::push_strokes);

	ClassDB::bind_method(D_METHOD("get_depth_texture"), &CalicoPainter::get_depth_texture);
	ClassDB::bind_method(D_METHOD("get_work_texture"), &CalicoPainter::get_work_texture);
	ClassDB::bind_method(D_METHOD("get_stroke_overlay_texture"), &CalicoPainter::get_stroke_overlay_texture);
}

void CalicoPainter::_rt_destroy_fb(unsigned int fb_id)
{
	DEV_ASSERT(fb_id < FB_COUNT);
	Framebuffer& fb = framebuffers[fb_id];
	if (rd->framebuffer_is_valid(fb.framebuffer))
	{
		rd->free_rid(fb.framebuffer);
	}
	fb.framebuffer = RID{}; // do not clear the whole framebuffer as it contains the format
}
int64_t CalicoPainter::_rt_create_fb_fmt(const AttachmentInfo* attachments, const std::size_t count)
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

RenderPipeline CalicoPainter::_rt_render_pipeline_create(const RenderPipelineCreateInfo &info)
{
	ERR_FAIL_COND_V(info.spv.is_null() || !info.spv.is_valid(), RenderPipeline{});
	RID shader = rd->shader_create_from_spirv(info.spv);
	ERR_FAIL_COND_V(!shader.is_valid(), RenderPipeline{});
	ERR_FAIL_COND_V_MSG(info.depth_write && !info.depth_test, RenderPipeline{}, "depth write only works when depth test is also true");
	Ref<RDPipelineMultisampleState> ms_state = memnew(RDPipelineMultisampleState);
	ms_state->set_sample_count(SAMPLE_COUNT);
	Ref<RDPipelineRasterizationState> raster_state = memnew(RDPipelineRasterizationState);
	raster_state->set_cull_mode(info.cull_mode);
	raster_state->set_front_face(RenderingDevice::POLYGON_FRONT_FACE_COUNTER_CLOCKWISE);
	raster_state->set_wireframe(false);
	Ref<RDPipelineDepthStencilState> ds_state = memnew(RDPipelineDepthStencilState);
	ds_state->set_enable_depth_test(info.depth_test),
	ds_state->set_enable_depth_write(info.depth_write);
	ds_state->set_enable_stencil(false);
	ds_state->set_depth_compare_operator(RenderingDevice::COMPARE_OP_GREATER);
	RID pipeline = rd->render_pipeline_create(shader, info.framebuffer_fmt, info.vertex_fmt, info.primitive_type, raster_state, ms_state, ds_state, memnew(RDPipelineColorBlendState));
	if (!pipeline.is_valid())
	{
		rd->free_rid(shader);
		ERR_FAIL_V_MSG(RenderPipeline{}, "failed to create render pipeline");
	}
	return RenderPipeline{ .pipeline = Pipeline{ .shader = shader, .pipeline = pipeline }, .framebuffer_fmt = info.framebuffer_fmt, .vertex_fmt = info.vertex_fmt };
}

Pipeline CalicoPainter::_rt_compute_pipeline_create(Ref<RDShaderSPIRV> spv)
{
	ERR_FAIL_COND_V(spv.is_null(), Pipeline{});
	Pipeline result;
	result.shader = rd->shader_create_from_spirv(spv);
	ERR_FAIL_COND_V(!result.shader.is_valid(), Pipeline{});
	result.pipeline = rd->compute_pipeline_create(result.shader);
	ERR_FAIL_COND_V(!rd->compute_pipeline_is_valid(result.pipeline), Pipeline{});
	return result;
}

void CalicoPainter::push_strokes(PackedFloat32Array i_data)
{
	constexpr std::size_t STROKE_POINT_FLOATS = 5;
	constexpr std::size_t STROKE_SEGM_FLOATS = STROKE_POINT_FLOATS * 2;

	if (i_data.is_empty())
	{
		// no data: no-op
		return;
	}

	ERR_FAIL_COND(i_data.size() % STROKE_SEGM_FLOATS != 0);

	const std::size_t n = i_data.size() / STROKE_SEGM_FLOATS;

	std::scoped_lock lk{ resource_mutex };

	const std::size_t offset = strokes.size();
	strokes.reserve(offset + n);
	const float* ptr = i_data.ptr();
	static auto to_stroke_pt = [](const float*& src, gpu::StrokePoint& pt) -> void
		{
			pt.pos.x = *src++;
			pt.pos.y = *src++;
			float tilt_x = *src++; // reading to avoid undefined behavior with double operator++ in a function invocation
			float tilt_y = *src++;
			pt.tilt = gpu::pack_snorm2x16(tilt_x, tilt_y);
			pt.strength = *src++;
		};
	
	for (std::size_t i = 0; i < n; ++i)
	{
		gpu::StrokeSegment segm{};
		to_stroke_pt(ptr, segm.a);
		to_stroke_pt(ptr, segm.b);
		strokes.push_back(std::move(segm));
	}

	pending_work.store(true, std::memory_order_release);
}

// cancel pending work
void CalicoPainter::cancel()
{
	render_thread_dispatch(&CalicoPainter::_rt_cancel);
}

void CalicoPainter::_rt_cancel()
{
	ERR_FAIL_COND(!is_ready());
	_rt_clear_pending_work();
}

void CalicoPainter::_rt_clear_pending_work()
{
	if (rd->texture_is_valid(stroke_overlay_texture))
	{
		Error err = rd->texture_clear(stroke_overlay_texture, Color(0.f, 0.f, 0.f, 1.f), 0, 1, 0, 1);
		ERR_FAIL_COND_MSG(err != OK, "could not clear overlay texture");
	}
	pending_work.store(false, std::memory_order_release);
	
}

bool CalicoPainter::set_camera_data(const Transform3D& i_camera_transform, const Projection& i_projection)
{
	std::scoped_lock lock{ resource_mutex };
	ERR_FAIL_COND_V(has_pending_work(), false);
	// the view transform is the inverse of the camera transform
	gpu::store_transform(i_camera_transform.affine_inverse(), scene.view.m);
	Projection p;
	p.set_depth_correction(true);
	p = p * i_projection;
	gpu::store_projection(p, scene.projection.m);
	scene_buf_dirty = true;
	return true;
}
bool CalicoPainter::set_model_matrix(const Transform3D& i_model_transform)
{
	std::scoped_lock lk{ resource_mutex };
	ERR_FAIL_COND_V(has_pending_work(), false);
	gpu::store_transform(i_model_transform, scene.model.m);
	scene_buf_dirty = true;
	return true;
}

bool CalicoPainter::set_brush_data(Ref<CalicoBrush> i_brush)
{
	ERR_FAIL_COND_V(i_brush.is_null(), false);

	std::scoped_lock lk{ resource_mutex };

	ERR_FAIL_COND_V(has_pending_work(), false);
	brush = i_brush->data();
	brush_buf_dirty = true;
	return true;
}

void CalicoPainter::flush()
{
	render_thread_dispatch(&CalicoPainter::_rt_flush);
}

RID CalicoPainter::get_depth_texture() const
{
	RenderingServer* rs = RenderingServer::get_singleton();
	ERR_FAIL_COND_V(!rs || !rs->is_on_render_thread(), RID{});
	return depth_texture;
}

RID CalicoPainter::get_work_texture() const
{
	RenderingServer* rs = RenderingServer::get_singleton();
	ERR_FAIL_COND_V(!rs || !rs->is_on_render_thread(), RID{});
	return work_texture;
}

RID CalicoPainter::get_stroke_overlay_texture() const
{
	RenderingServer* rs = RenderingServer::get_singleton();
	ERR_FAIL_COND_V(!rs || !rs->is_on_render_thread(), RID{});
	return stroke_overlay_texture;
}

void CalicoPainter::_rt_flush()
{
	ERR_FAIL_COND(!is_ready());
	ERR_FAIL_COND(!rd->texture_is_valid(target_texture) || !rd->texture_is_valid(depth_texture));
	
	
	// if (!has_pending_work())
	// {
	// 	return;
	// }
	
	// update all sets
	_rt_update_resource_sets();
	// dispatch relevant work
	_rt_dispatch_passes();
}

void CalicoPainter::_rt_update_resource_sets()
{
	std::scoped_lock lk{ resource_mutex };
	copy_buf.clear();
	if (scene_buf_dirty)
	{
		constexpr std::size_t scene_size_bytes = sizeof(gpu::Scene);
		copy_buf.resize(scene_size_bytes);
		std::memcpy(copy_buf.ptrw(), &scene, scene_size_bytes);
		
		Error err = rd->buffer_update(scene_buffer, 0, scene_size_bytes, copy_buf);
		ERR_FAIL_COND(err != OK);
		scene_buf_dirty = false;
		
		// no need to recreate the set
	}

	if (brush_buf_dirty)
	{
		constexpr std::size_t brush_size_bytes = sizeof(gpu::Brush);
		copy_buf.resize(brush_size_bytes);
		std::memcpy(copy_buf.ptrw(), &brush, brush_size_bytes);
		Error err = rd->buffer_update(brush_buffer, 0, brush_size_bytes, copy_buf);
		ERR_FAIL_COND(err != OK);
		brush_buf_dirty = false;
	}

	if (std::size_t n = strokes.size(); n > 0)
	{
		constexpr std::size_t segm_size_bytes = sizeof(gpu::StrokeSegment);
		constexpr std::size_t max_stroke_batch = GPU_STROKE_BUFFER_SIZE / segm_size_bytes;
		std::size_t copied = Math::min(max_stroke_batch, n);

		// top left (tl) and bottom right (br)
		Vector2 tl{ strokes[0].a.pos.x, strokes[0].a.pos.y };
		Vector2 br = tl;
		for (std::size_t i = 0; i < copied; ++i)
		{
			const gpu::StrokeSegment& s = strokes[i];
			tl.x = Math::min(tl.x, Math::min(s.a.pos.x, s.b.pos.x));
			tl.y = Math::min(tl.y, Math::min(s.a.pos.y, s.b.pos.y));
			br.x = Math::max(br.x, Math::max(s.a.pos.x, s.b.pos.x));
			br.y = Math::max(br.y, Math::max(s.a.pos.y, s.b.pos.y));
		}
		Vector2 radius{ brush.radius, brush.radius };
		Vector2 ws_size = workspace_size;
		constexpr Vector2 ZERO{ 0.f, 0.f };
		tl = (tl - radius).clamp(ZERO, ws_size);
		br = (br + radius).clamp(ZERO, ws_size);

		// copy batch params
		stroke_batch.stroke_count = copied;
		stroke_batch.bb_min.x = int32_t(Math::floor(tl.x));
		stroke_batch.bb_min.y = int32_t(Math::floor(tl.y));
		stroke_batch.bb_max.x = int32_t(Math::ceil(br.x));
		stroke_batch.bb_max.y = int32_t(Math::ceil(br.y));

		// copy strokes
		std::size_t bytes = copied * segm_size_bytes;
		copy_buf.resize(bytes);
		std::memcpy(copy_buf.ptrw(), strokes.ptr(), bytes);
		Error err = rd->buffer_update(stroke_buffer, 0, bytes, copy_buf);
		ERR_FAIL_COND(err != OK);
				
		// clear memory
		if (copied == n)
		{
			// copied all strokes. Clear buffer
			strokes.clear();
		}
		else
		{
			// move the last n - copied strokes at the beginning of the array. Resize
			gpu::StrokeSegment* dst = strokes.ptr();
			gpu::StrokeSegment* src = strokes.ptr() + copied;
			gpu::StrokeSegment* end = strokes.ptr() + n;
			while (src != end)
			{
				std::swap(*dst++, *src++);
			}
			strokes.resize(n - copied);
		}
	}
	else
	{
		stroke_batch.stroke_count = 0;
	}

	copy_buf.clear();
}

void CalicoPainter::_rt_dispatch_passes()
{
	{
		// depth prepass
		int64_t list = rd->draw_list_begin(framebuffers[FB_DEPTH].framebuffer, RenderingDevice::DRAW_CLEAR_DEPTH, {}, 0.f); // reverse-z
		rd->draw_list_bind_render_pipeline(list, depth_prepass.pipeline.pipeline);
		rd->draw_list_bind_vertex_array(list, mesh.vertex_array);
		rd->draw_list_bind_index_array(list, mesh.index_array);
		rd->draw_list_bind_uniform_set(list, scene_set, SET_WORLD);
		rd->draw_list_draw(list, true, 1);
		rd->draw_list_end();
	}

	// update overlay
	if (stroke_batch.stroke_count > 0)
	{
		// dispatch size
		int32_t dx = stroke_batch.bb_max.x - stroke_batch.bb_min.x;
		int32_t dy = stroke_batch.bb_max.y - stroke_batch.bb_min.y;
		ERR_FAIL_COND(dx < 0 || dy < 0);
		uint32_t size_x = Math::division_round_up((uint32_t)dx, ACCUMULATE_WORKGROUP_DIM_X);
		uint32_t size_y = Math::division_round_up((uint32_t)dy, ACCUMULATE_WORKGROUP_DIM_Y);
		
		int64_t list = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(list, workspace_accumulate.pipeline);
		rd->compute_list_bind_uniform_set(list, brush_set, SET_BRUSH);
		rd->compute_list_bind_uniform_set(list, acc_stroke_set, SET_PASS);
		std::size_t pc_bytes = sizeof(gpu::StrokeBatchInfo);
		copy_buf.resize(pc_bytes);
		std::memcpy(copy_buf.ptrw(), &stroke_batch, pc_bytes);

		rd->compute_list_set_push_constant(list, copy_buf, pc_bytes);
		rd->compute_list_dispatch(list, size_x, size_y, 1);
		rd->compute_list_end();
	}
}

void CalicoPainter::commit()
{
	render_thread_dispatch(&CalicoPainter::_rt_commit);
}

void CalicoPainter::_rt_commit()
{
	if (!has_pending_work())
	{
		return;
	}
	_rt_flush();
	
	ERR_FAIL_COND(!rd->texture_is_valid(target_texture) || !rd->texture_is_valid(work_texture));
	
	Vector3 to_pos{ float(uv_space_size.x), float(uv_space_size.y), 0.f };
	Vector3 size{ to_pos.x , to_pos.y, 1.f }; // from_pos is 0 on all axes. size.z is 1 since this is a 2D texture
	Error err = rd->texture_copy(work_texture, target_texture, Vector3{ 0.f, 0.f, 0.f }, to_pos, size, 0, 0, 0, 0);
	ERR_FAIL_COND(err != OK);
	
	_rt_clear_pending_work();
}



}
