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
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include "calico/calico_brush.h"
#include "calico/lambda_callable.h"
#include "shader_data_model"

using namespace godot;

namespace calico
{

template <typename F>
void render_thread_dispatch(F&& fn) { RenderingServer::get_singleton()->call_on_render_thread(callable_lambda(std::forward<F>(fn))); }

}

#define RENDER_THREAD_DISPATCH ::calico::render_thread_dispatch

namespace calico
{

constexpr RenderingDevice::DataFormat DEPTH_FORMAT = RenderingDevice::DATA_FORMAT_D32_SFLOAT;
static const BitField<RenderingDevice::TextureUsageBits> DEPTH_USAGE = RenderingDevice::TEXTURE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT;
constexpr RenderingDevice::DataFormat STROKE_FORMAT = RenderingDevice::DATA_FORMAT_R16_UNORM;
static const BitField<RenderingDevice::TextureUsageBits> STROKE_STAMP_USAGE = RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT;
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
		bool uniform_set_create(TypedArray<Ref<RDUniform>> uniforms, RID shader, uint32_t set_idx, RID& o_set, const String* res_name=nullptr);
		RID create_texture2d(RenderingDevice::DataFormat fmt, Vector2i size, BitField<RenderingDevice::TextureUsageBits> usage, bool discardable = false);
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


	enum FramebufferID : unsigned int
	{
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
	RID stroke_uv_texture = RID{};
	RID target_texture = RID{}; // non-owned. Target texture in which we will write the accumulated UV data
	RID work_texture = RID{}; // texture used to apply brushes to the target textures. The result is then copied from this to target texture

	// resources
	mutable std::mutex resource_mutex;
	gpu::Scene scene = {};
	gpu::Brush brush = {};
	gpu::StrokeBatchInfo stroke_batch = {};
	LocalVector<gpu::StrokeSegment> strokes = {};
	// dirty flags
	bool scene_buf_dirty = true;
	bool brush_buf_dirty = true;

	// buffers
	RID scene_buffer = RID{};
	RID brush_buffer = RID{};
	RID stroke_buffer = RID{};

	enum PassID : unsigned int
	{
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
		// load depth
		Pass& depth_prepass = passes[PASS_DEPTH_PREPASS];
		depth_prepass.name = "DEPTH PREPASS";
		Ref<RDShaderFile> sh_file = loader->load(gpu::get_shader_path("workspace_depth"));
		ERR_FAIL_COND(sh_file.is_null());
		depth_prepass.pso = ctx.render_pipeline_create(RenderPipelineCreateInfo{
			.spv = sh_file->get_spirv(),
			.framebuffer_fmt = framebuffers[FB_DEPTH].fmt,
			.vertex_fmt = vertex_fmt,
			.samples = RenderingDevice::TEXTURE_SAMPLES_1,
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
		workspace_accumulate_pass.name = "WORKSPACE ACCUMULATE PASS";
		Ref<RDShaderFile> sh_file = loader->load(gpu::get_shader_path("workspace_accumulate"));
		ERR_FAIL_COND(sh_file.is_null());
		workspace_accumulate_pass.pso = ctx.compute_pipeline_create(sh_file->get_spirv());
		ERR_FAIL_COND(!workspace_accumulate_pass.pso.is_valid());
	}
	
	{
		// load stamp_uv
		Pass& stamp_uv_pass = passes[PASS_STAMP_UV];
		stamp_uv_pass.name = "STAMP UV PASS";
		Ref<RDShaderFile> sh_file = loader->load(gpu::get_shader_path("stamp_uv"));
		ERR_FAIL_COND(sh_file.is_null());
		stamp_uv_pass.pso = ctx.render_pipeline_create(RenderPipelineCreateInfo{
			.spv = sh_file->get_spirv(),
			.framebuffer_fmt = framebuffers[FB_STAMP].fmt,
			.vertex_fmt = vertex_fmt,
			.samples = RenderingDevice::TEXTURE_SAMPLES_1,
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
	ctx.uniform_set_create({ u_ssbo(scene_buffer, BIND_SCENE) }, depth_prepass.pso.shader, SET_ID, depth_prepass.uset, &uset_name);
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
		workspace_accumulate_pass.pso.shader, SET_ID, workspace_accumulate_pass.uset, &uset_name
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
		, stamp_uv_pass.pso.shader, SET_ID, stamp_uv_pass.uset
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
			u_texture(stroke_uv_texture, BIND_STAMP_UV_TEX)
		}
		, pass.pso.shader, SET_ID, pass.uset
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


void CalicoPainter::set_mesh(Ref<ArrayMesh> i_mesh, int32_t i_surface /*= 0*/)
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


void CalicoPainter::set_target_texture(Ref<Texture2D> i_target)
{
	RID texture = RID{};

	if (!i_target.is_null())
	{
		texture = i_target->get_rid();
	}

	RENDER_THREAD_DISPATCH(
		[ptr = pimpl, texture = texture, work = work]() -> void 
		{ 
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
	BitField<RenderingDevice::TextureUsageBits> expected_usage = RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT;
	ERR_FAIL_COND_MSG((usage & expected_usage) != expected_usage, "target texture must allow copy to and sampling");
	Vector2i size{ (int32_t)tex_data->get_width(), (int32_t)tex_data->get_height() };
	

	const BitField<RenderingDevice::TextureUsageBits> work_usage = RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT;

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
			.cull_mode = RenderingDevice::POLYGON_CULL_DISABLED, // we are working with triangles in uv space
			.primitive_type = RenderingDevice::RENDER_PRIMITIVE_TRIANGLES,
			.depth_test = false,
			.depth_write = false,
			.color_attachment_count = 1
			});
		ERR_FAIL_COND(!apply_pass.pso.is_valid());
	}
	

	work_texture = ctx.create_texture2d(fmt, size, work_usage);
	ERR_FAIL_COND_MSG(!ctx.rd->texture_is_valid(work_texture), "failed to create work texture");
	stroke_uv_texture = ctx.create_texture2d(STROKE_FORMAT, size, STROKE_STAMP_USAGE);
	ERR_FAIL_COND_MSG(!ctx.rd->texture_is_valid(stroke_uv_texture), "failed to create stroke uv texture");
	// stroke uv texture should never fail: we validated the format in _rt_init()
	uv_space_size = size;
	target_texture = tmp_target;

	// recreate framebuffers
	// stamp framebuffer: writes onto the stroke uv texture (does not change with target texture format)
	framebuffers[FB_STAMP].framebuffer = ctx.rd->framebuffer_create({ stroke_uv_texture }, framebuffers[FB_STAMP].fmt);
	ERR_FAIL_COND(!ctx.rd->framebuffer_is_valid(framebuffers[FB_STAMP].framebuffer));
	framebuffers[FB_APPLY].framebuffer = ctx.rd->framebuffer_create({ work_texture }, framebuffers[FB_APPLY].fmt);
	ERR_FAIL_COND(!ctx.rd->framebuffer_is_valid(framebuffers[FB_APPLY].framebuffer));
	
	scene.uv_space_size.x = uv_space_size.x;
	scene.uv_space_size.y = uv_space_size.y;
	scene_buf_dirty = true;
}



bool CalicoPainter::PainterImpl::RDContext::uniform_set_create(TypedArray<Ref<RDUniform>> uniforms, RID shader, uint32_t set_idx, RID& o_set, const String* res_name)
{
	uniform_set_destroy(o_set);
	ERR_FAIL_COND_V(!shader.is_valid(), false);
	o_set = rd->uniform_set_create(uniforms, shader, set_idx);
	ERR_FAIL_COND_V(!rd->uniform_set_is_valid(o_set), false);
	return true;
}

RID CalicoPainter::PainterImpl::RDContext::create_texture2d(RenderingDevice::DataFormat fmt, Vector2i size, BitField<RenderingDevice::TextureUsageBits> usage, bool discardable /*= false*/)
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
}

void CalicoPainter::PainterImpl::set_workspace_size(Vector2i i_size)
{
	if (i_size == workspace_size)
	{
		return;
	}

	destroy_workspace_gpu_resources();
	workspace_size = i_size.max(Vector2i{ 0, 0 });

	ERR_FAIL_COND(i_size.x <= 0 || i_size.y <= 0);

	depth_texture = ctx.create_texture2d(DEPTH_FORMAT, workspace_size, DEPTH_USAGE, false);
	ERR_FAIL_COND(!ctx.rd->texture_is_valid(depth_texture));
	stroke_overlay_texture = ctx.create_texture2d(STROKE_FORMAT, workspace_size, RenderingDevice::TEXTURE_USAGE_STORAGE_BIT | RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT);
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
	bool (CalicoPainter:: * set_brush_data_method)(Ref<CalicoBrush>) = &CalicoPainter::set_brush_data; // disambiguate between overloaded functions
	ClassDB::bind_method(D_METHOD("set_brush_data", "i_brush"), set_brush_data_method);
	void (CalicoPainter:: * push_strokes_method)(PackedFloat32Array) = &CalicoPainter::push_strokes; // disambiguate between overloaded functions
	ClassDB::bind_method(D_METHOD("push_strokes", "data"), push_strokes_method);

	ClassDB::bind_method(D_METHOD("get_depth_texture"), &CalicoPainter::get_depth_texture);
	ClassDB::bind_method(D_METHOD("get_work_texture"), &CalicoPainter::get_work_texture);
	ClassDB::bind_method(D_METHOD("get_stroke_overlay_texture"), &CalicoPainter::get_stroke_overlay_texture);
}

int64_t CalicoPainter::PainterImpl::RDContext::framebuffer_fmt_create(const AttachmentInfo * attachments, const std::size_t count)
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

Pipeline CalicoPainter::PainterImpl::RDContext::render_pipeline_create(const RenderPipelineCreateInfo &info)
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

Pipeline CalicoPainter::PainterImpl::RDContext::compute_pipeline_create(Ref<RDShaderSPIRV> spv)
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


bool CalicoPainter::set_brush_data(Ref<CalicoBrush> i_brush)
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

bool CalicoPainter::is_mesh_compatible(Ref<Mesh> i_mesh, uint32_t i_surface)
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
	

	bool needs_depth = scene_buf_dirty;
	if (scene_buf_dirty)
	{
		update_scene_buffer();
	}
	if (brush_buf_dirty)
	{
		update_brush_buffer();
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
		uint32_t segm_size_bytes = (uint32_t)sizeof(gpu::StrokeSegment);
		uint32_t max_stroke_batch = GPU_STROKE_BUFFER_SIZE / segm_size_bytes;
		uint32_t copied = Math::min(max_stroke_batch, n);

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

void CalicoPainter::PainterImpl::RDContext::draw_pass(Pass& pass, const DrawPassParams& draw_params)
{
	rd->draw_command_begin_label(pass.name, Color{ 1.f, 1.f, 1.f, 1.f });
	int64_t list = rd->draw_list_begin(draw_params.framebuffer, draw_params.flags, draw_params.clear_colors, draw_params.depth_clear_color);
	rd->draw_list_bind_render_pipeline(list, pass.pso.pipeline);
	rd->draw_list_bind_uniform_set(list, pass.uset, SET_ID);
	if (!draw_params.push_constants.is_empty())
	{
		rd->draw_list_set_push_constant(list, draw_params.push_constants, draw_params.push_constants.size());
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
void CalicoPainter::PainterImpl::RDContext::compute_pass(Pass& pass, const ComputePassParams& compute_params)
{
	rd->draw_command_begin_label(pass.name, Color{ 1.f, 1.f, 1.f, 1.f });
	int64_t list = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(list, pass.pso.pipeline);
	rd->compute_list_bind_uniform_set(list, pass.uset, SET_ID);
	if (!compute_params.push_constants.is_empty())
	{
		rd->compute_list_set_push_constant(list, compute_params.push_constants, compute_params.push_constants.size());
	}
	rd->compute_list_dispatch(list, compute_params.group_size_x, compute_params.group_size_y, compute_params.group_size_z);
	rd->compute_list_end();
	rd->draw_command_end_label();
}
void CalicoPainter::PainterImpl::run_accumulate_pass()
{
	// update overlay
	if (stroke_batch.stroke_count < 0)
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
	int32_t dx = stroke_batch.bb_max.x - stroke_batch.bb_min.x;
	int32_t dy = stroke_batch.bb_max.y - stroke_batch.bb_min.y;
	ERR_FAIL_COND(dx < 0 || dy < 0);
	uint32_t size_x = Math::division_round_up((uint32_t)dx, ACCUMULATE_WORKGROUP_DIM_X);
	uint32_t size_y = Math::division_round_up((uint32_t)dy, ACCUMULATE_WORKGROUP_DIM_Y);
	std::size_t pc_bytes = sizeof(gpu::StrokeBatchInfo);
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
