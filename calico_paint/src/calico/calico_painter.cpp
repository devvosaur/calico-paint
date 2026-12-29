#include "calico/calico_painter.h"
#include <godot_cpp/classes/rd_vertex_attribute.hpp>
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rd_shader_file.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include "calico/calico_brush.h"
#include "calico/rd_context.h"
#include "shader_data_model"


using namespace godot;


namespace calico
{

constexpr RenderingDevice::DataFormat DEPTH_FORMAT = RenderingDevice::DATA_FORMAT_D32_SFLOAT;
static const BitField<RenderingDevice::TextureUsageBits> DEPTH_USAGE = RenderingDevice::TEXTURE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT;
constexpr RenderingDevice::DataFormat STROKE_FORMAT = RenderingDevice::DATA_FORMAT_R16_UNORM;
static const BitField<RenderingDevice::TextureUsageBits> STROKE_STAMP_USAGE = RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT;
constexpr RenderingDevice::DataFormat UV_ISLAND_FORMAT = RenderingDevice::DATA_FORMAT_R8_UNORM;
static const BitField<RenderingDevice::TextureUsageBits> UV_ISLAND_MASK_USAGE = RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT;
constexpr RenderingDevice::DataFormat UV_DILATION_MAP_ROW_OFFSET_FORMAT = RenderingDevice::DATA_FORMAT_R8_SINT;
static const BitField<RenderingDevice::TextureUsageBits> UV_DILATION_MAP_ROW_OFFSET_USAGE = RenderingDevice::TEXTURE_USAGE_STORAGE_BIT;
constexpr RenderingDevice::DataFormat UV_DILATION_MAP_FORMAT = RenderingDevice::DATA_FORMAT_R8G8_SINT;
static const BitField<RenderingDevice::TextureUsageBits> UV_DILATION_MAP_USAGE = RenderingDevice::TEXTURE_USAGE_STORAGE_BIT;
constexpr RenderingDevice::TextureSamples SAMPLE_COUNT = RenderingDevice::TEXTURE_SAMPLES_1;
static constexpr uint32_t GPU_STROKE_BUFFER_SIZE = 1U << 18; // 256kB


class CalicoPainter::PainterImpl : public std::enable_shared_from_this<CalicoPainter::PainterImpl>
{
	// to forbid creation of PainterImpl from outside of the class
	struct PrivateTag 
	{ 
		explicit PrivateTag() = default;
	};
public:
	PainterImpl(PrivateTag) {}
	static std::shared_ptr<CalicoPainter::PainterImpl> create()
	{
		return std::make_shared<CalicoPainter::PainterImpl>(PrivateTag());
	}
	~PainterImpl() { }
	void initialize();
	void shutdown();
	void cancel();
	void flush();
	void commit();
	void clear_pending_work();
	void set_workspace_size(Vector2i i_size);
	void set_target_texture(RID i_rs_texture);
	void set_mesh(PackedVector3Array vertices, PackedVector3Array normals, PackedVector2Array uvs, PackedInt32Array indices);
	void set_camera_data(const Transform3D& i_camera_transform, const Projection& i_projection);
	void set_model_matrix(const Transform3D& i_model_transform);
	void set_brush_data(gpu::Brush i_brush);
	void push_strokes(LocalVector<gpu::StrokeSegment>&& i_strokes);
	void destroy_mesh();
	RID get_depth_texture() const { return depth_texture; }
	RID get_stroke_overlay_texture() const { return stroke_overlay_texture; }
	RID get_work_texture() const { return work_texture; }
	RID get_stamp_uv() const { return stroke_uv_texture; }
private:
	template <typename T>
	Error buffer_update(RID buf, uint32_t offset, const T* data, uint32_t count)
	{
		REQUIRE_PODLIKE(T)

		ERR_FAIL_COND_V(!buf.is_valid(), FAILED);

		uint32_t bytes = (uint32_t)sizeof(T) * count;
		copy_buf.resize(bytes);
		std::memcpy(copy_buf.ptrw(), data, bytes);
		Error err = ctx.rd->buffer_update(buf, offset, bytes, copy_buf);
		ERR_FAIL_COND_V_MSG(err != OK, err, "failed to update buffer");
		return err;
	}

	void update_scene_buffer();
	void update_brush_buffer();
	void upload_strokes();

	void run_depth_prepass();
	void run_accumulate_pass();
	void run_stamp_uv_pass();
	void run_apply_pass();
	void build_dilation_map();

	void destroy_workspace_gpu_resources();
	void destroy_persistent_gpu_resources();
	// keep_pso = true is needed when recreating the resources but the target format does not change: skip an avoidable pipeline recompilation
	void destroy_uvspace_gpu_resources(bool keep_pso = false);

	// handle set creation
	static Ref<RDUniform> as_uniform(RID* rids, uint32_t count, RenderingDevice::UniformType type, uint32_t binding);
	static Ref<RDUniform> u_ssbo(RID buf, uint32_t binding) { return as_uniform(&buf, 1, RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, binding); }
	static Ref<RDUniform> u_sampler(RID sampler, uint32_t binding) { return as_uniform(&sampler, 1, RenderingDevice::UNIFORM_TYPE_SAMPLER, binding); }
	static Ref<RDUniform> u_image(RID img, uint32_t binding) { return as_uniform(&img, 1, RenderingDevice::UNIFORM_TYPE_IMAGE, binding); }
	static Ref<RDUniform> u_texture(RID tex, uint32_t binding) { return as_uniform(&tex, 1, RenderingDevice::UNIFORM_TYPE_TEXTURE, binding); }

	void create_depth_prepass_set();
	void create_workspace_accumulate_pass_set();
	void create_stamp_uv_pass_set();
	void create_apply_pass_set();

	

	enum FramebufferID : unsigned int
	{
		FB_UV_ISLANDS, // fill uv island
		FB_DEPTH, // calculate depth
		FB_STAMP, // world to UV space, using depth
		FB_APPLY, // apply changes to the target
		FB_COUNT
	};

	RDContext ctx = {};
	int64_t vertex_fmt = -1;
	Framebuffer framebuffers[FB_COUNT] = {};
	GpuMesh mesh = {};
	RID lin_sampler = {};

	// texture data
	Vector2i uv_space_size = Vector2i{ 0, 0 }; // how many pixels in the target texture and the stroke texture
	Vector2i workspace_size = Vector2i{ 0, 0 }; // how many pixels in the camera space? This is used for depth and stroke overlay
	// workspace space
	RID depth_texture = RID{};
	RID stroke_overlay_texture = RID{}; // may be removed if we pass the stroke data directly into the stamp pass
	// UV space
	RID dilation_map_texture = RID{};
	RID stroke_uv_texture = RID{};
	RID target_texture = RID{}; // non-owned. Target texture in which we will write the accumulated UV data
	RID work_texture = RID{}; // texture used to apply brushes to the target textures. The result is then copied from this to target texture

	// resources
	gpu::Scene scene = {};
	gpu::Brush brush = {};
	gpu::StrokeBatchInfo stroke_batch = {};
	LocalVector<gpu::StrokeSegment> strokes = {};
	// dirty flags
	bool mesh_changed = true;
	bool scene_buf_dirty = true;
	bool brush_buf_dirty = true;
	bool needs_dilation_map = true;

	// buffers
	RID scene_buffer = RID{};
	RID brush_buffer = RID{};
	RID stroke_buffer = RID{};

	enum PassID : unsigned int
	{
		PASS_FILL_UV_ISLANDS,
		PASS_BUILD_DILATION_MAP,
		PASS_DEPTH_PREPASS,
		PASS_WORKSPACE_ACCUMULATE,
		PASS_STAMP_UV,
		PASS_APPLY,
		PASS_COUNT
	};
	// passes. For the painter, each pass is one pipeline/draw call
	Pass passes[PASS_COUNT] = {};

	bool needs_commit = false;

	Ref<RDShaderSPIRV> apply_pass_spv = nullptr;
	// scratch
	PackedByteArray copy_buf = {};

};

CalicoPainter::CalicoPainter()
	: pimpl{ PainterImpl::create() }
	, depth{ memnew(Texture2DRD) }
	, work{ memnew(Texture2DRD) }
	, overlay{ memnew(Texture2DRD) }
{
	RENDER_THREAD_DISPATCH([ptr = pimpl]() -> void { ptr->initialize(); });
}

CalicoPainter::~CalicoPainter()
{
	// ok: dispatched on render thread internally
	depth->set_texture_rd_rid(RID{});
	work->set_texture_rd_rid(RID{});
	overlay->set_texture_rd_rid(RID{});
	RENDER_THREAD_DISPATCH([ptr = pimpl]() -> void { ptr->shutdown(); });
}



void CalicoPainter::PainterImpl::initialize()
{
	ResourceLoader* loader = ResourceLoader::get_singleton();
	ERR_FAIL_NULL(loader);
	
	RenderingServer* rs = RenderingServer::get_singleton();
	ctx.rd = rs ? rs->get_rendering_device() : nullptr;
	ERR_FAIL_NULL_MSG(ctx.rd, "missing rendering device");

	{
		bool supported =ctx.rd->texture_is_format_supported_for_usage(DEPTH_FORMAT, DEPTH_USAGE);
		ERR_FAIL_COND_MSG(!supported, vformat("depth format %d - depth and/or sampling is not supported", DEPTH_FORMAT));

		supported = ctx.rd->sampler_is_format_supported_for_filter(DEPTH_FORMAT, RenderingDevice::SAMPLER_FILTER_NEAREST);
		ERR_FAIL_COND_MSG(!supported, vformat("nearest sampler is not supported with the required depth format %d", DEPTH_FORMAT));
		supported = ctx.rd->texture_is_format_supported_for_usage(STROKE_FORMAT, RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT);
		ERR_FAIL_COND_MSG(!supported, vformat("stroke format %d must be usable for both storage and sampling", STROKE_FORMAT));
		supported = ctx.rd->sampler_is_format_supported_for_filter(STROKE_FORMAT, RenderingDevice::SAMPLER_FILTER_LINEAR);
		ERR_FAIL_COND_MSG(!supported, vformat("linear sampler is not supported for stroke format %d", STROKE_FORMAT));
	}

	{
		// create framebuffer formats
		AttachmentInfo a_info{ .fmt = DEPTH_FORMAT , .samples = SAMPLE_COUNT, .usage = DEPTH_USAGE };
		framebuffers[FB_DEPTH].fmt = ctx.framebuffer_fmt_create(&a_info, 1);
		ERR_FAIL_COND(framebuffers[FB_DEPTH].fmt < 0);
		a_info = AttachmentInfo{ .fmt = UV_ISLAND_FORMAT, .samples = SAMPLE_COUNT, .usage = UV_ISLAND_MASK_USAGE };
		framebuffers[FB_UV_ISLANDS].fmt = ctx.framebuffer_fmt_create(&a_info, 1);
		ERR_FAIL_COND(framebuffers[FB_UV_ISLANDS].fmt < 0);
		a_info = AttachmentInfo{ .fmt = STROKE_FORMAT, .samples = SAMPLE_COUNT, .usage = STROKE_STAMP_USAGE };
		framebuffers[FB_STAMP].fmt = ctx.framebuffer_fmt_create(&a_info, 1);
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
		lin_sampler = ctx.rd->sampler_create(sampler_state);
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
		add_vert_attr(VERT_ATTR_POSITION, 0, 0, RenderingDevice::DATA_FORMAT_R32G32B32_SFLOAT, 12, RenderingDevice::VERTEX_FREQUENCY_VERTEX);
		// normals
		add_vert_attr(VERT_ATTR_NORMAL, 1, 0, RenderingDevice::DATA_FORMAT_R32G32B32_SFLOAT, 12, RenderingDevice::VERTEX_FREQUENCY_VERTEX);
		// uvs
		add_vert_attr(VERT_ATTR_UV, 2, 0, RenderingDevice::DATA_FORMAT_R32G32_SFLOAT, 8, RenderingDevice::VERTEX_FREQUENCY_VERTEX);

		vertex_fmt = ctx.rd->vertex_format_create(vertex_attributes);
	}

	{
		// load fill_uv_islands
		Pass& pass = passes[PASS_FILL_UV_ISLANDS];
		pass.set_idx = INVALID_SET;
		pass.name = "FILL UV ISLANDS";
		Ref<RDShaderFile> sh_file = loader->load(gpu::get_shader_path("fill_uv_islands"));
		ERR_FAIL_COND(sh_file.is_null());
		pass.pso = ctx.render_pipeline_create(RenderPipelineCreateInfo{
			.spv = sh_file->get_spirv(),
			.framebuffer_fmt = framebuffers[FB_UV_ISLANDS].fmt,
			.vertex_fmt = vertex_fmt,
			.samples = RenderingDevice::TEXTURE_SAMPLES_1,
			.front_face = RenderingDevice::POLYGON_FRONT_FACE_CLOCKWISE,
			.cull_mode = RenderingDevice::POLYGON_CULL_DISABLED,
			.primitive_type = RenderingDevice::RENDER_PRIMITIVE_TRIANGLES,
			.depth_test = false,
			.depth_write = false,
			.color_attachment_count = 1
			});
		ERR_FAIL_COND(!pass.pso.is_valid());
	}

	{
		// load dilation map
		Pass& pass = passes[PASS_BUILD_DILATION_MAP];
		pass.set_idx = SET_ID;
		pass.name = "BUILD DILATION MAP";
		Ref<RDShaderFile> sh_file = loader->load(gpu::get_shader_path("build_dilation_map"));
		ERR_FAIL_COND(sh_file.is_null());
		pass.pso = ctx.compute_pipeline_create(sh_file->get_spirv());
		ERR_FAIL_COND(!pass.pso.is_valid());
	}

	{
		// load depth
		Pass& depth_prepass = passes[PASS_DEPTH_PREPASS];
		depth_prepass.set_idx = SET_ID;
		depth_prepass.name = "DEPTH PREPASS";
		Ref<RDShaderFile> sh_file = loader->load(gpu::get_shader_path("workspace_depth"));
		ERR_FAIL_COND(sh_file.is_null());
		depth_prepass.pso = ctx.render_pipeline_create(RenderPipelineCreateInfo{
			.spv = sh_file->get_spirv(),
			.framebuffer_fmt = framebuffers[FB_DEPTH].fmt,
			.vertex_fmt = vertex_fmt,
			.samples = RenderingDevice::TEXTURE_SAMPLES_1,
			.front_face = RenderingDevice::POLYGON_FRONT_FACE_CLOCKWISE,
			.cull_mode = RenderingDevice::POLYGON_CULL_BACK,
			.primitive_type = RenderingDevice::RENDER_PRIMITIVE_TRIANGLES,
			.depth_test = true,
			.depth_write = true,
			.color_attachment_count = 0
		});
		ERR_FAIL_COND(!depth_prepass.pso.is_valid());
	}

	{
		// load workspace_accumulate
		Pass& workspace_accumulate_pass = passes[PASS_WORKSPACE_ACCUMULATE];
		workspace_accumulate_pass.set_idx = SET_ID;
		workspace_accumulate_pass.name = "WORKSPACE ACCUMULATE PASS";
		Ref<RDShaderFile> sh_file = loader->load(gpu::get_shader_path("workspace_accumulate"));
		ERR_FAIL_COND(sh_file.is_null());
		workspace_accumulate_pass.pso = ctx.compute_pipeline_create(sh_file->get_spirv());
		ERR_FAIL_COND(!workspace_accumulate_pass.pso.is_valid());
	}
	
	{
		// load stamp_uv
		Pass& stamp_uv_pass = passes[PASS_STAMP_UV];
		stamp_uv_pass.set_idx = SET_ID;
		stamp_uv_pass.name = "STAMP UV PASS";
		Ref<RDShaderFile> sh_file = loader->load(gpu::get_shader_path("stamp_uv"));
		ERR_FAIL_COND(sh_file.is_null());
		stamp_uv_pass.pso = ctx.render_pipeline_create(RenderPipelineCreateInfo{
			.spv = sh_file->get_spirv(),
			.framebuffer_fmt = framebuffers[FB_STAMP].fmt,
			.vertex_fmt = vertex_fmt,
			.samples = RenderingDevice::TEXTURE_SAMPLES_1,
			.front_face = RenderingDevice::POLYGON_FRONT_FACE_CLOCKWISE,
			.cull_mode = RenderingDevice::POLYGON_CULL_DISABLED, // we are working with triangles in uv space
			.primitive_type = RenderingDevice::RENDER_PRIMITIVE_TRIANGLES,
			.depth_test = false,
			.depth_write = false,
			.color_attachment_count = 1
		});
		ERR_FAIL_COND(!stamp_uv_pass.pso.is_valid());
	}

	{
		// apply pipeline
		Pass& apply_pass = passes[PASS_APPLY];
		apply_pass.set_idx = SET_ID;
		apply_pass.name = "APPLY PASS";
		// cannot load the apply pass. Store its spirv
		Ref<RDShaderFile> sh_file = loader->load(gpu::get_shader_path("apply_pass"));
		ERR_FAIL_COND(sh_file.is_null());
		apply_pass_spv = sh_file->get_spirv();
		ERR_FAIL_COND(apply_pass_spv.is_null());
	}
	
	{
		// create buffers
		scene_buffer = ctx.rd->storage_buffer_create(sizeof(gpu::Scene));
		brush_buffer = ctx.rd->storage_buffer_create(sizeof(gpu::Brush));
		stroke_buffer = ctx.rd->storage_buffer_create(GPU_STROKE_BUFFER_SIZE);
		ERR_FAIL_COND(!scene_buffer.is_valid() || !brush_buffer.is_valid() || !stroke_buffer.is_valid());
	}
	
	{
		// create sets that do not need re-creation
		create_depth_prepass_set();
	}
	
	set_camera_data(Transform3D{}, Projection{});
	set_model_matrix(Transform3D{});
}

void CalicoPainter::PainterImpl::shutdown()
{
	destroy_uvspace_gpu_resources();
	destroy_workspace_gpu_resources();
	destroy_mesh();
	destroy_persistent_gpu_resources();
}

void CalicoPainter::PainterImpl::destroy_workspace_gpu_resources()
{
	ctx.framebuffer_destroy(framebuffers[FB_DEPTH].framebuffer);

	// destroy sets that depend on workspace data (if any)
	ctx.uniform_set_destroy(passes[PASS_WORKSPACE_ACCUMULATE].uset);
	ctx.uniform_set_destroy(passes[PASS_STAMP_UV].uset);

	// no need to destroy pipelines since the framebuffer format does not change

	ctx.texture_destroy(depth_texture);
	ctx.texture_destroy(stroke_overlay_texture);
	workspace_size = Vector2i{ 0, 0 };
}

void CalicoPainter::PainterImpl::destroy_uvspace_gpu_resources(bool keep_pso /*= false*/)
{
	ctx.uniform_set_destroy(passes[PASS_APPLY].uset);
	if (!keep_pso)
	{
		// PASS_APPLY pipeline depends on FB_APPLY format. Destroy it
		ctx.pipeline_destroy(passes[PASS_APPLY].pso);
	}

	ctx.framebuffer_destroy(framebuffers[FB_APPLY].framebuffer);
	ctx.framebuffer_destroy(framebuffers[FB_STAMP].framebuffer);
	ctx.texture_destroy(work_texture);
	ctx.texture_destroy(stroke_uv_texture);
	ctx.texture_destroy(dilation_map_texture);
	target_texture = RID{}; // not owned
	uv_space_size = Vector2i{ 0, 0 };
}

Ref<RDUniform> CalicoPainter::PainterImpl::as_uniform(RID* rids, uint32_t count, RenderingDevice::UniformType type, uint32_t binding)
{
	ERR_FAIL_NULL_V(rids, nullptr);
	Ref<RDUniform> uniform = memnew(RDUniform);
	uniform->set_binding(binding);
	uniform->set_uniform_type(type);
	for (uint32_t i = 0; i < count; ++i)
	{
		uniform->add_id(*(rids + i));
	}
	return uniform;
}


void CalicoPainter::PainterImpl::create_depth_prepass_set()
{
	static const String uset_name{ "depth_prepass_uset" };
	Pass& depth_prepass = passes[PASS_DEPTH_PREPASS];
	ctx.uniform_set_create({ u_ssbo(scene_buffer, BIND_SCENE) }, depth_prepass.pso.shader, depth_prepass.set_idx, depth_prepass.uset, &uset_name);
}

void CalicoPainter::PainterImpl::create_workspace_accumulate_pass_set()
{
	static const String uset_name{ "workspace_accumulate_pass_uset" };
	ERR_FAIL_COND(!stroke_overlay_texture.is_valid());
	Pass& workspace_accumulate_pass = passes[PASS_WORKSPACE_ACCUMULATE];
	ctx.uniform_set_create(
		{ 
			u_ssbo(brush_buffer, BIND_BRUSH_DATA), 
			u_ssbo(stroke_buffer, BIND_STROKE_SEGMENTS), 
			u_image(stroke_overlay_texture, BIND_STROKE_OVERLAY_IMG)
		}, 
		workspace_accumulate_pass.pso.shader, workspace_accumulate_pass.set_idx, workspace_accumulate_pass.uset, &uset_name
	);
	
}

void CalicoPainter::PainterImpl::create_stamp_uv_pass_set()
{
	// create stamp uv set
	ERR_FAIL_COND(!depth_texture.is_valid() || !stroke_overlay_texture.is_valid());
	Pass& stamp_uv_pass = passes[PASS_STAMP_UV];
	ctx.uniform_set_create(
		{ 
			u_ssbo(scene_buffer, BIND_SCENE),
			u_sampler(lin_sampler, BIND_LIN_SAMPLER),
			u_texture(depth_texture, BIND_DEPTH_TEX),
			u_texture(stroke_overlay_texture, BIND_STROKE_OVERLAY_TEX)
		}
		, stamp_uv_pass.pso.shader, stamp_uv_pass.set_idx, stamp_uv_pass.uset
	);
}

void CalicoPainter::PainterImpl::create_apply_pass_set()
{
	ERR_FAIL_COND(!depth_texture.is_valid() || !stroke_overlay_texture.is_valid());
	Pass& pass = passes[PASS_APPLY];
	ctx.uniform_set_create(
		{
			u_sampler(lin_sampler, BIND_LIN_SAMPLER),
			u_ssbo(brush_buffer, BIND_BRUSH_DATA),
			u_texture(target_texture, BIND_SRC_TEX),
			u_texture(stroke_uv_texture, BIND_STAMP_UV_TEX),
			u_image(dilation_map_texture, BIND_UV_DILATION_MAP_IMG)
		}
		, pass.pso.shader, pass.set_idx, pass.uset
	);
}

void CalicoPainter::PainterImpl::destroy_persistent_gpu_resources()
{
	// destroy resources that remain alive until the painter must be shutdown. 
	// This attempts to clear all passes for simplicity as it must only be called on teardown
	for (Pass& pass : passes)
	{
		ctx.uniform_set_destroy(pass.uset);
		ctx.pipeline_destroy(pass.pso);
	}

	ctx.sampler_destroy(lin_sampler);

	ctx.buffer_destroy(scene_buffer);
	ctx.buffer_destroy(brush_buffer);
	ctx.buffer_destroy(stroke_buffer);

	ctx = {};
}


void CalicoPainter::set_mesh(const Ref<ArrayMesh>& i_mesh, int32_t i_surface /*= 0*/)
{
	if (i_mesh.is_null())
	{
		RENDER_THREAD_DISPATCH([ptr = pimpl]() -> void { ptr->destroy_mesh(); });
		return;
	}

	ERR_FAIL_COND_MSG(!is_mesh_compatible(i_mesh, i_surface), "incompatible mesh: surface id must be valid, mesh must be an array mesh with primitive type = triangles and must have vertex, normal, tex_uv and index");
	

	Array mesh_data = i_mesh->surface_get_arrays(i_surface);

	PackedVector3Array vertices = mesh_data[Mesh::ARRAY_VERTEX];
	PackedVector3Array normals = mesh_data[Mesh::ARRAY_NORMAL];
	PackedVector2Array uvs = mesh_data[Mesh::ARRAY_TEX_UV];
	PackedInt32Array indices = mesh_data[Mesh::ARRAY_INDEX];
	RENDER_THREAD_DISPATCH(
		[ptr = pimpl, vertices = std::move(vertices), normals = std::move(normals), uvs = std::move(uvs), indices = std::move(indices)]() -> void 
		{
			ptr->set_mesh(vertices, normals, uvs, indices);
		}
	);
	
}


void CalicoPainter::set_target_texture(const Ref<Texture2D>& i_target)
{
	RID texture = RID{};

	if (!i_target.is_null())
	{
		texture = i_target->get_rid();
	}

	RENDER_THREAD_DISPATCH(
		[ptr = pimpl, texture = texture, work = work]() -> void 
		{
			work->set_texture_rd_rid(RID{});
			ptr->set_target_texture(texture);
			work->set_texture_rd_rid(ptr->get_work_texture());
		}
	);
}


void CalicoPainter::set_workspace_size(Vector2i i_size)
{
	RENDER_THREAD_DISPATCH(
		[ptr = pimpl, i_size, depth = depth, overlay = overlay]() -> void 
		{
			// replace Texture2DRD rids before attempting to edit the textures.
			// Otherwise, the next texture rd rid assignment might trigger errors due to invalid texture RIDs
			depth->set_texture_rd_rid(RID{});
			overlay->set_texture_rd_rid(RID{});
			ptr->set_workspace_size(i_size);
			depth->set_texture_rd_rid(ptr->get_depth_texture());
			overlay->set_texture_rd_rid(ptr->get_stroke_overlay_texture());
		}
	);
}


void CalicoPainter::PainterImpl::destroy_mesh()
{
	if (!mesh.is_valid())
	{
		return;
	}

	ctx.free_rid(mesh.index_array);
	ctx.free_rid(mesh.vertex_array);
	ctx.free_rid(mesh.index_buffer);
	for (RID buf : mesh.vertex_buffers)
	{
		ctx.buffer_destroy(buf);
	}
	mesh = {};
}

void CalicoPainter::PainterImpl::set_target_texture(RID i_rs_texture)
{
	RID tmp_target = RID{};
	if (i_rs_texture.is_valid())
	{
		RenderingServer* rs = RenderingServer::get_singleton();
		ERR_FAIL_NULL(rs);
		tmp_target = rs->texture_get_rd_texture(i_rs_texture);
	}

	RenderingDevice::DataFormat prev_fmt = RenderingDevice::DATA_FORMAT_MAX;
	if (ctx.rd->texture_is_valid(target_texture))
	{
		Ref<RDTextureFormat> tf = ctx.rd->texture_get_format(tmp_target);
		prev_fmt = tf->get_format();
	}

	if (tmp_target == target_texture)
	{
		// same texture. Do nothing
		return;
	}
	
	if (!ctx.rd->texture_is_valid(tmp_target))
	{
		destroy_uvspace_gpu_resources();
		return;
	}

		
	Ref<RDTextureFormat> tex_data = ctx.rd->texture_get_format(tmp_target);
	RenderingDevice::DataFormat fmt = tex_data->get_format();
	bool keep_pso = prev_fmt == fmt;
	destroy_uvspace_gpu_resources(keep_pso);
	ERR_FAIL_COND_MSG(tex_data->get_depth() != 1, "texture must be a 2D non-array texture");
	BitField<RenderingDevice::TextureUsageBits> usage = tex_data->get_usage_bits();
	BitField<RenderingDevice::TextureUsageBits> expected_usage = RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT;
	ERR_FAIL_COND_MSG((usage & expected_usage) != expected_usage, "target texture must allow copy from, copy to and sampling");
	Vector2i size{ (int32_t)tex_data->get_width(), (int32_t)tex_data->get_height() };
	

	const BitField<RenderingDevice::TextureUsageBits> work_usage = RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT;

	// FB_APPLY depends on the target texture format
	AttachmentInfo a_info{ .fmt = fmt, .samples = SAMPLE_COUNT, .usage = work_usage };
	framebuffers[FB_APPLY].fmt = ctx.framebuffer_fmt_create(&a_info, 1);
	ERR_FAIL_COND(framebuffers[FB_APPLY].fmt < 0);

	if (!keep_pso)
	{
		// apply pass: recreate
		Pass& apply_pass = passes[PASS_APPLY];
		apply_pass.pso = ctx.render_pipeline_create(RenderPipelineCreateInfo{
			.spv = apply_pass_spv,
			.framebuffer_fmt = framebuffers[FB_APPLY].fmt,
			.vertex_fmt = -1,
			.samples = RenderingDevice::TEXTURE_SAMPLES_1,
			.front_face = RenderingDevice::POLYGON_FRONT_FACE_CLOCKWISE,
			.cull_mode = RenderingDevice::POLYGON_CULL_DISABLED, // we are working with triangles in uv space
			.primitive_type = RenderingDevice::RENDER_PRIMITIVE_TRIANGLES,
			.depth_test = false,
			.depth_write = false,
			.color_attachment_count = 1
			});
		ERR_FAIL_COND(!apply_pass.pso.is_valid());
	}
	

	static const String work_texture_name{ "WORK TEXTURE" };
	static const String stroke_uv_texture_name{ "STROKE UV" };
	static const String dilation_map_texture_name{ "DILATION MAP" };

	work_texture = ctx.create_texture2d(fmt, size, work_usage, &work_texture_name);
	ERR_FAIL_COND_MSG(!ctx.rd->texture_is_valid(work_texture), "failed to create work texture");
	stroke_uv_texture = ctx.create_texture2d(STROKE_FORMAT, size, STROKE_STAMP_USAGE, &stroke_uv_texture_name);
	ERR_FAIL_COND_MSG(!ctx.rd->texture_is_valid(stroke_uv_texture), "failed to create stroke uv texture");
	dilation_map_texture = ctx.create_texture2d(UV_DILATION_MAP_FORMAT, size, UV_DILATION_MAP_USAGE, &dilation_map_texture_name);
	ERR_FAIL_COND_MSG(!ctx.rd->texture_is_valid(dilation_map_texture), "failed to create dilation map texture");
	// stroke uv texture should never fail: we validated the format in _rt_init()
	uv_space_size = size;
	target_texture = tmp_target;
	
	// copy
	{
		Vector3 size{ float(uv_space_size.x), float(uv_space_size.y), 1.f }; // size.z is 1 since this is a 2D texture
		// from_pos and to_pos: starting position on from/to texture, both must be Vector3{ 0, 0, 0 } in this case
		Error err = ctx.rd->texture_copy(target_texture, work_texture, Vector3{ 0.f, 0.f, 0.f }, Vector3{ 0.f, 0.f, 0.f }, size, 0, 0, 0, 0);
		ERR_FAIL_COND(err != OK);
	}

	// recreate framebuffers
	// stamp framebuffer: writes onto the stroke uv texture (does not change with target texture format)
	framebuffers[FB_STAMP].framebuffer = ctx.rd->framebuffer_create({ stroke_uv_texture }, framebuffers[FB_STAMP].fmt);
	ERR_FAIL_COND(!ctx.rd->framebuffer_is_valid(framebuffers[FB_STAMP].framebuffer));
	framebuffers[FB_APPLY].framebuffer = ctx.rd->framebuffer_create({ work_texture }, framebuffers[FB_APPLY].fmt);
	ERR_FAIL_COND(!ctx.rd->framebuffer_is_valid(framebuffers[FB_APPLY].framebuffer));
	
	scene.uv_space_size.x = uv_space_size.x;
	scene.uv_space_size.y = uv_space_size.y;
	scene_buf_dirty = true;

	needs_dilation_map = true;
}



void CalicoPainter::PainterImpl::set_mesh(PackedVector3Array vertices, PackedVector3Array normals, PackedVector2Array uvs, PackedInt32Array indices)
{
	ERR_FAIL_COND_MSG(vertex_fmt < 0, "vertex format is not valid");
	destroy_mesh();

	const uint32_t index_count = (uint32_t)indices.size();
	mesh.index_buffer = ctx.rd->index_buffer_create(index_count, RenderingDevice::INDEX_BUFFER_FORMAT_UINT32);
	ctx.rd->buffer_update(mesh.index_buffer, 0, (uint32_t)(index_count * sizeof(int32_t)), indices.to_byte_array());
	mesh.index_array = ctx.rd->index_array_create(mesh.index_buffer, 0, index_count);
	
	const uint32_t vert_count = (uint32_t)vertices.size();
	constexpr uint32_t vec3_size = (uint32_t)sizeof(Vector3);
	constexpr uint32_t vec2_size = (uint32_t)sizeof(Vector2);
	const uint32_t vec3_buf_bytes = vert_count * vec3_size;
	const uint32_t vec2_buf_bytes = vert_count * vec2_size;
	// vertices
	RID buf = ctx.rd->vertex_buffer_create(vec3_buf_bytes);
	ctx.rd->buffer_update(buf, 0, vec3_buf_bytes, vertices.to_byte_array());
	mesh.vertex_buffers.push_back(buf);
	// normals
	buf = ctx.rd->vertex_buffer_create(vec3_buf_bytes);
	ctx.rd->buffer_update(buf, 0, vec3_buf_bytes, normals.to_byte_array());
	mesh.vertex_buffers.push_back(buf);
	// uvs
	buf = ctx.rd->vertex_buffer_create(vec2_buf_bytes);
	ctx.rd->buffer_update(buf, 0, vec2_buf_bytes, uvs.to_byte_array());
	mesh.vertex_buffers.push_back(buf);
	
	mesh.vertex_array = ctx.rd->vertex_array_create(vert_count, vertex_fmt, mesh.vertex_buffers);
	mesh.vertex_fmt = vertex_fmt;

	mesh_changed = true;
	needs_dilation_map = true;
}

void CalicoPainter::PainterImpl::set_workspace_size(Vector2i i_size)
{
	if (i_size == workspace_size)
	{
		return;
	}

	destroy_workspace_gpu_resources();
	workspace_size = i_size.max(Vector2i{ 0, 0 });
	if (i_size.x == 0 || i_size.y == 0)
	{
		// empty workspace
		workspace_size = Vector2i{ 0, 0 };
		return;
	}
	ERR_FAIL_COND(i_size.x < 0 || i_size.y < 0);

	static const String depth_texture_name{ "DEPTH TEXTURE" };
	static const String stroke_overlay_texture_name{ "STROKE OVERLAY" };
	depth_texture = ctx.create_texture2d(DEPTH_FORMAT, workspace_size, DEPTH_USAGE, &depth_texture_name);
	ERR_FAIL_COND(!ctx.rd->texture_is_valid(depth_texture));
	stroke_overlay_texture = ctx.create_texture2d(STROKE_FORMAT, workspace_size, RenderingDevice::TEXTURE_USAGE_STORAGE_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT, &stroke_overlay_texture_name);
	ERR_FAIL_COND(!ctx.rd->texture_is_valid(stroke_overlay_texture));
	// now create FB_DEPTH framebuffer
	framebuffers[FB_DEPTH].framebuffer = ctx.rd->framebuffer_create({ depth_texture }, framebuffers[FB_DEPTH].fmt);
	ERR_FAIL_COND(!ctx.rd->framebuffer_is_valid(framebuffers[FB_DEPTH].framebuffer));
	
	scene.workspace_size.x = workspace_size.x;
	scene.workspace_size.y = workspace_size.y;
	scene_buf_dirty = true;
}

void CalicoPainter::_bind_methods()
{
	ClassDB::bind_method(D_METHOD("set_mesh", "i_mesh", "i_surface"), &CalicoPainter::set_mesh, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("set_target_texture", "i_target_texture"), &CalicoPainter::set_target_texture);
	ClassDB::bind_method(D_METHOD("set_workspace_size", "i_size"), &CalicoPainter::set_workspace_size);
	ClassDB::bind_method(D_METHOD("cancel"), &CalicoPainter::cancel);
	ClassDB::bind_method(D_METHOD("commit"), &CalicoPainter::commit);
	ClassDB::bind_method(D_METHOD("flush"), &CalicoPainter::flush);
	ClassDB::bind_method(D_METHOD("set_camera_data", "i_camera_transform", "i_projection"), &CalicoPainter::set_camera_data);
	ClassDB::bind_method(D_METHOD("set_model_matrix", "i_model_transform"), &CalicoPainter::set_model_matrix);
	bool (CalicoPainter:: * set_brush_data_method)(const Ref<CalicoBrush>&) = &CalicoPainter::set_brush_data; // disambiguate between overloaded functions
	ClassDB::bind_method(D_METHOD("set_brush_data", "i_brush"), set_brush_data_method);
	void (CalicoPainter:: * push_strokes_method)(PackedFloat32Array) = &CalicoPainter::push_strokes; // disambiguate between overloaded functions
	ClassDB::bind_method(D_METHOD("push_strokes", "data"), push_strokes_method);

	ClassDB::bind_method(D_METHOD("get_depth_texture"), &CalicoPainter::get_depth_texture);
	ClassDB::bind_method(D_METHOD("get_work_texture"), &CalicoPainter::get_work_texture);
	ClassDB::bind_method(D_METHOD("get_stroke_overlay_texture"), &CalicoPainter::get_stroke_overlay_texture);

	ClassDB::bind_static_method(CalicoPainter::get_class_static(), D_METHOD("is_mesh_compatible", "i_mesh", "i_surface"), &CalicoPainter::is_mesh_compatible);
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
}

void CalicoPainter::push_strokes(const LocalVector<gpu::StrokeSegment>& i_strokes)
{
	if (i_strokes.is_empty()) [[unlikely]]
	{
		return;
	}

	std::size_t offset = strokes.size();
	std::size_t count = i_strokes.size();
	strokes.resize(offset + count);
	std::memcpy(strokes.ptr() + offset, i_strokes.ptr(), sizeof(gpu::StrokeSegment) * count);
}


void CalicoPainter::PainterImpl::push_strokes(LocalVector<gpu::StrokeSegment>&& i_strokes)
{
	strokes.reserve(strokes.size() + i_strokes.size());
	for (auto it = i_strokes.begin(), end = i_strokes.end(); it != end; ++it)
	{
		strokes.push_back(std::move(*it));
	}
	i_strokes.reset();
}

// cancel pending work
void CalicoPainter::cancel()
{
	RENDER_THREAD_DISPATCH([ptr = pimpl]() -> void { ptr->cancel(); });
}

void CalicoPainter::PainterImpl::cancel()
{
	clear_pending_work();
}

void CalicoPainter::PainterImpl::clear_pending_work()
{
	if (ctx.rd->texture_is_valid(stroke_overlay_texture))
	{
		Error err = ctx.rd->texture_clear(stroke_overlay_texture, Color(0.f, 0.f, 0.f, 1.f), 0, 1, 0, 1);
		ERR_FAIL_COND_MSG(err != OK, "could not clear overlay texture");
	}
	strokes.clear();
	needs_commit = false;
}

void CalicoPainter::set_camera_data(const Transform3D& i_camera_transform, const Projection& i_projection)
{
	RENDER_THREAD_DISPATCH([ptr = pimpl, cam = i_camera_transform, proj = i_projection]() -> void { ptr->set_camera_data(cam, proj); });
}
void CalicoPainter::PainterImpl::set_camera_data(const Transform3D& i_camera_transform, const Projection& i_projection)
{
	// the view transform is the inverse of the camera transform
	gpu::store_transform(i_camera_transform.affine_inverse(), scene.view.m);
	Projection p;
	p.set_depth_correction(true);
	p = p * i_projection;
	gpu::store_projection(p, scene.projection.m);
	scene_buf_dirty = true;
}

void CalicoPainter::set_model_matrix(const Transform3D& i_model_transform)
{
	RENDER_THREAD_DISPATCH([ptr = pimpl, model = i_model_transform]() -> void { ptr->set_model_matrix(model); });
}
void CalicoPainter::PainterImpl::set_model_matrix(const Transform3D & i_model_transform)
{
	//ERR_FAIL_COND(has_pending_work());
	gpu::store_transform(i_model_transform, scene.model.m);
	scene_buf_dirty = true;
}


void CalicoPainter::PainterImpl::set_brush_data(gpu::Brush i_brush)
{
	brush = std::move(i_brush);
	brush_buf_dirty = true;
}


bool CalicoPainter::set_brush_data(const Ref<CalicoBrush>& i_brush)
{
	ERR_FAIL_COND_V(i_brush.is_null(), false);
	set_brush_data(i_brush->data());
	return true;
}
void CalicoPainter::set_brush_data(gpu::Brush i_brush)
{
	RENDER_THREAD_DISPATCH([ptr = pimpl, brush = std::move(i_brush)]() -> void { ptr->set_brush_data(brush); });
}
void CalicoPainter::flush()
{
	LocalVector<gpu::StrokeSegment> tmp;
	tmp.reserve(strokes.size());
	std::swap(strokes, tmp);
	RENDER_THREAD_DISPATCH(
		[ptr = pimpl, strokes = std::move(tmp)]() mutable -> void 
		{ 
			ptr->push_strokes(std::move(strokes));
			ptr->flush(); 
		}
	);
}

bool CalicoPainter::is_mesh_compatible(const Ref<Mesh>& i_mesh, uint32_t i_surface)
{
	Ref<ArrayMesh> array_mesh = i_mesh;
	if (array_mesh.is_null())
	{
		return false;
	}
	if (i_surface >= array_mesh->get_surface_count())
	{
		return false;
	}

	if (array_mesh->surface_get_primitive_type(i_surface) != Mesh::PRIMITIVE_TRIANGLES)
	{
		return false;
	}

	BitField<ArrayMesh::ArrayFormat> array_fmt = array_mesh->surface_get_format(i_surface);
	const BitField<ArrayMesh::ArrayFormat> desired_attribs = ArrayMesh::ARRAY_FORMAT_VERTEX
		| ArrayMesh::ARRAY_FORMAT_NORMAL
		| ArrayMesh::ARRAY_FORMAT_TEX_UV
		| ArrayMesh::ARRAY_FORMAT_INDEX
		;
	
	return (array_fmt & desired_attribs) == desired_attribs;
}

Ref<Texture2DRD> CalicoPainter::get_depth_texture() const
{
	return depth;
}

Ref<Texture2DRD> CalicoPainter::get_work_texture() const
{
	return work;
}

Ref<Texture2DRD> CalicoPainter::get_stroke_overlay_texture() const
{
	return overlay;
}

void CalicoPainter::PainterImpl::flush()
{
	ERR_FAIL_COND(!ctx.rd->texture_is_valid(target_texture) || !ctx.rd->texture_is_valid(depth_texture) || !mesh.is_valid());
	
	bool needs_depth = scene_buf_dirty || mesh_changed;
	mesh_changed = false; // clear mesh changed
	if (scene_buf_dirty)
	{
		update_scene_buffer();
	}
	if (brush_buf_dirty)
	{
		update_brush_buffer();
	}

	if (needs_dilation_map)
	{
		build_dilation_map();
		needs_dilation_map = false;
	}


	if (needs_depth)
	{
		run_depth_prepass();
	}

	const bool has_work = strokes.size();
	std::size_t stroke_count = strokes.size();
	std::size_t retries = 0;
	constexpr std::size_t max_retries = 16;
	while (!strokes.is_empty())
	{
		if (stroke_count != strokes.size())
		{
			stroke_count = strokes.size();
			retries = 0;
		}
		else if (++retries >= max_retries)
		{
			ERR_FAIL_MSG("failed to apply strokes");
		}

		upload_strokes();
		run_accumulate_pass();
	}

	if (has_work)
	{
		run_stamp_uv_pass();
		run_apply_pass();

		needs_commit = true;
	}
}


void CalicoPainter::PainterImpl::update_scene_buffer()
{
	Error err = buffer_update(scene_buffer, 0, &scene, 1);
	if (err == OK)
	{
		scene_buf_dirty = false;
	}
}
void CalicoPainter::PainterImpl::update_brush_buffer()
{
	Error err = buffer_update(brush_buffer, 0, &brush, 1);
	if (err == OK)
	{
		brush_buf_dirty = false;
	}
}
		
void CalicoPainter::PainterImpl::upload_strokes()
{
	if (uint32_t n = strokes.size(); n > 0)
	{
		const uint32_t segm_size_bytes = (uint32_t)sizeof(gpu::StrokeSegment);
		const uint32_t max_stroke_batch = GPU_STROKE_BUFFER_SIZE / segm_size_bytes;
		const uint32_t copied = Math::min(max_stroke_batch, n);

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
		// brush radius plus a .5f margin for AA. Here the margin is 1px to avoid floor() and ceil() before converting to integer
		const float outer = brush.radius + 1.f; 
		const Vector2 margin{ outer, outer };
		Vector2 ws_size = workspace_size;
		constexpr Vector2 ZERO{ 0.f, 0.f };
		tl = (tl - margin).clamp(ZERO, ws_size);
		br = (br + margin).clamp(ZERO, ws_size);

		// copy batch params
		stroke_batch.stroke_count = copied;
		stroke_batch.bb_min.x = int32_t(Math::floor(tl.x));
		stroke_batch.bb_min.y = int32_t(Math::floor(tl.y));
		stroke_batch.bb_max.x = int32_t(Math::ceil(br.x));
		stroke_batch.bb_max.y = int32_t(Math::ceil(br.y));

		// copy strokes
		Error err = buffer_update(stroke_buffer, 0, strokes.ptr(), copied * segm_size_bytes);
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

}

void CalicoPainter::PainterImpl::run_depth_prepass()
{
	// depth prepass
	Pass& depth_prepass = passes[PASS_DEPTH_PREPASS];
	if (!ctx.rd->uniform_set_is_valid(depth_prepass.uset))
	{
		// this should never happen
		create_depth_prepass_set();
	}
	ctx.draw_pass(
		depth_prepass, 
		DrawPassParams{
			.framebuffer = framebuffers[FB_DEPTH].framebuffer,
			.flags = RenderingDevice::DRAW_CLEAR_DEPTH,
			.depth_clear_color = 0.f, // reverse-z
			.mesh = &mesh
		}
	);
}

void CalicoPainter::PainterImpl::run_accumulate_pass()
{
	// update overlay
	if (stroke_batch.stroke_count <= 0)
	{
		return;
	}

	Pass& workspace_accumulate_pass = passes[PASS_WORKSPACE_ACCUMULATE];
	if (!ctx.rd->uniform_set_is_valid(workspace_accumulate_pass.uset))
	{
		// create set if it was invalidated or never created
		create_workspace_accumulate_pass_set();
	}

	// dispatch size
	const int32_t dx = stroke_batch.bb_max.x - stroke_batch.bb_min.x;
	const int32_t dy = stroke_batch.bb_max.y - stroke_batch.bb_min.y;
	ERR_FAIL_COND(dx < 0 || dy < 0);
	const uint32_t size_x = Math::division_round_up((uint32_t)dx, ACCUMULATE_WORKGROUP_DIM_X);
	const uint32_t size_y = Math::division_round_up((uint32_t)dy, ACCUMULATE_WORKGROUP_DIM_Y);
	if (size_x == 0 || size_y == 0)
	{
		// nothing to do
		return;
	}
	
	const std::size_t pc_bytes = sizeof(gpu::StrokeBatchInfo);
	copy_buf.resize(pc_bytes);
	std::memcpy(copy_buf.ptrw(), &stroke_batch, pc_bytes);
	ctx.compute_pass(
		workspace_accumulate_pass,
		ComputePassParams{
			.push_constants = copy_buf,
			.group_size_x = size_x,
			.group_size_y = size_y
		}
	);
}

void CalicoPainter::PainterImpl::run_stamp_uv_pass()
{
	Pass& stamp_uv_pass = passes[PASS_STAMP_UV];
	if (!ctx.rd->uniform_set_is_valid(stamp_uv_pass.uset))
	{
		create_stamp_uv_pass_set();
	}
	ctx.draw_pass(stamp_uv_pass, 
		DrawPassParams{ 
			.framebuffer = framebuffers[FB_STAMP].framebuffer, 
			.flags = RenderingDevice::DRAW_CLEAR_ALL, 
			.clear_colors = { Color{ 0.f, 0.f, 0.f, 0.f } }, 
			.mesh = &mesh 
		}
	);
}

void CalicoPainter::PainterImpl::run_apply_pass()
{
	Pass& pass = passes[PASS_APPLY];
	if (!ctx.rd->uniform_set_is_valid(pass.uset))
	{
		create_apply_pass_set();
	}
	ctx.draw_pass(pass,
		DrawPassParams{
			.framebuffer = framebuffers[FB_APPLY].framebuffer,
			.flags = RenderingDevice::DRAW_CLEAR_ALL,
			.clear_colors = { Color{ 0.f, 0.f, 0.f, 0.f } },
			.mesh = nullptr
		}
	);
}

void CalicoPainter::PainterImpl::build_dilation_map()
{
	// create temporary texture and draw the island mask
	static const String uv_island_mask_texture_name{ "[TMP] UV ISLAND MASK" };
	RID uv_island_mask = ctx.create_texture2d(UV_ISLAND_FORMAT, uv_space_size, UV_ISLAND_MASK_USAGE, &uv_island_mask_texture_name);
	framebuffers[FB_UV_ISLANDS].framebuffer = ctx.rd->framebuffer_create({ uv_island_mask }, framebuffers[FB_UV_ISLANDS].fmt);
	constexpr gpu::vec4 mask_color{ .x = 1.f, .y = 1.f, .z = 1.f, .w = 1.f };

	copy_buf.resize(sizeof(gpu::vec4));
	std::memcpy(copy_buf.ptrw(), &mask_color, sizeof(gpu::vec4));
	ctx.draw_pass(passes[PASS_FILL_UV_ISLANDS],
		DrawPassParams{
			.framebuffer = framebuffers[FB_UV_ISLANDS].framebuffer,
			.flags = RenderingDevice::DRAW_CLEAR_ALL,
			.clear_colors = { Color{ 0.f, 0.f, 0.f, 0.f } },
			.push_constants = copy_buf,
			.mesh = &mesh
		}
	);

	// compute the dilation map from the island mask
	const uint32_t size_x = Math::division_round_up((uint32_t)uv_space_size.x, BUILD_DILATION_MAP_DIM_X);
	const uint32_t size_y = Math::division_round_up((uint32_t)uv_space_size.y, BUILD_DILATION_MAP_DIM_Y);


	static const String dilation_map_row_offset_texture_name{ "[TMP] UV DILATION MAP ROW OFFSET" };
	RID dilation_map_row_offset_texture = ctx.create_texture2d(UV_DILATION_MAP_ROW_OFFSET_FORMAT, uv_space_size, UV_DILATION_MAP_ROW_OFFSET_USAGE, &dilation_map_row_offset_texture_name);

	static const String bdm_set_name{ "build_dilation_map_uset" };
	Pass& bdm_pass = passes[PASS_BUILD_DILATION_MAP];
	ctx.uniform_set_create(
		{
			u_image(uv_island_mask, BIND_UV_ISLAND_MASK_IMG),
			u_image(dilation_map_row_offset_texture, BIND_UV_DILATION_MAP_ROW_OFFSET_IMG),
			u_image(dilation_map_texture, BIND_UV_DILATION_MAP_IMG)
		}, bdm_pass.pso.shader, SET_ID, bdm_pass.uset, &bdm_set_name
	);

	// find a radius that scales with uv space size
	gpu::DilationMapInfo data{ .dilation_radius = gpu::uint(Math::clamp(Math::max(uv_space_size.x, uv_space_size.y) / 256, 1, 32)) };
	copy_buf.resize(sizeof(gpu::DilationMapInfo));

	constexpr gpu::uint pass_indices[2] = { DILATION_MAP_PASS_ROWS, DILATION_MAP_PASS_COLS };
	for (gpu::uint idx : pass_indices)
	{
		data.pass_idx = idx;
		std::memcpy(copy_buf.ptrw(), &data, sizeof(gpu::DilationMapInfo));

		ctx.compute_pass(bdm_pass,
			ComputePassParams{
				.push_constants = copy_buf,
				.group_size_x = size_x,
				.group_size_y = size_y,
				.group_size_z = 1
			}
		);
	}
	

	ctx.uniform_set_destroy(bdm_pass.uset);
	ctx.texture_destroy(dilation_map_row_offset_texture);
	ctx.texture_destroy(uv_island_mask);
}

void CalicoPainter::commit()
{
	RENDER_THREAD_DISPATCH([ptr = pimpl] () -> void { ptr->commit(); });
}

void CalicoPainter::PainterImpl::commit()
{
	flush();
	
	if (needs_commit)
	{
		ERR_FAIL_COND(!ctx.rd->texture_is_valid(target_texture) || !ctx.rd->texture_is_valid(work_texture));

		Vector3 size{ float(uv_space_size.x), float(uv_space_size.y), 1.f }; // size.z is 1 since this is a 2D texture
		// from_pos and to_pos: starting position on from/to texture, both must be Vector3{ 0, 0, 0 } in this case
		Error err = ctx.rd->texture_copy(work_texture, target_texture, Vector3{ 0.f, 0.f, 0.f }, Vector3{ 0.f, 0.f, 0.f }, size, 0, 0, 0, 0);
		// TODO: handle mipmaps?
		ERR_FAIL_COND(err != OK);

		clear_pending_work();
	}
}

}
