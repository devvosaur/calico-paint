#ifndef CALICO_CALICO_PAINTER_H
#define CALICO_CALICO_PAINTER_H
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <utility>
#include <atomic>
#include <mutex>
#include "calico/gpu_resources.h"
#include "calico/gpu_data.h"

namespace calico
{
using godot::RenderingServer;

class CalicoPainter : public Object
{
	GDCLASS(CalicoPainter, Object)
public:
	CalicoPainter();
	~CalicoPainter();
	
	void initialize();
	void set_mesh(Ref<ArrayMesh> i_mesh, int32_t i_surface = 0);
	void set_target_texture(Ref<Texture2D> i_target);
	bool is_ready() const { return initialized.load(std::memory_order_acquire); }
	void shutdown();
	bool can_delete_safely() const { return !is_ready(); }
	void set_workspace_size(Vector2i i_size);
	bool has_pending_work() const { return pending_work.load(std::memory_order_acquire); }
	bool set_camera_data(const Transform3D& i_camera_transform, const Projection& i_projection);
	bool set_model_matrix(const Transform3D& i_model_transform);
	// cancel pending work
	void cancel();
	// commit pending work: copy the work texture onto the target texture and clear all pending data
	void commit();
	// flush data: accumulate stroke data into the stroke overlay, apply the strokes to the work texture
	void flush();

	// these must be accessed only from the render thread
	RID get_depth_texture() const;
	RID get_work_texture() const;
private:
	template <typename F, typename ...Args>
	void render_thread_dispatch(F&& i_method, Args&&... i_args)
	{
		CalicoPainter::render_thread_dispatch(callable_mp(this, i_method).bind(std::forward<Args>(i_args)...));
	}
	static void render_thread_dispatch(Callable cb);

	void _rt_init();
	void _rt_shutdown();
	void _rt_set_mesh(PackedVector3Array vertices, PackedVector3Array normals, PackedVector2Array uvs, PackedInt32Array indices);
	void _rt_set_workspace_size(Vector2i i_size);
	void _rt_destroy_mesh();
	void _rt_set_target_texture(RID i_rs_texture);
	void _rt_destroy_texture(RID& src);
	RID _rt_create_texture2d(RenderingDevice::DataFormat fmt, Vector2i size, BitField<RenderingDevice::TextureUsageBits> usage, bool discardable = false);
	void _rt_destroy_fb(unsigned int fb_id);
	int64_t _rt_create_fb_fmt(const AttachmentInfo* attachments, const std::size_t count);
	RenderPipeline _rt_render_pipeline_create(const RenderPipelineCreateInfo& info);
	void _rt_destroy_pipeline(Pipeline& src);
	void _rt_cancel();
	void _rt_clear_pending_work();
	void _rt_flush();
	void _rt_commit();
	void _rt_update_resource_sets();
	void _rt_dispatch_passes();
	
	static void _bind_methods();

	/*
	*	Framebuffers:
	*	DEPTH: reads the mesh and writes the depth texture
	*	STAMP: reads the mesh, the depth texture, the stroke overlay and writes the stroke uv texture
	*	APPLY: reads the stroke uv texture and the target texture and applies the brush to a work texture
	*/
	enum FramebufferID : unsigned int
	{
		FB_DEPTH, // calculate depth
		FB_STAMP, // world to UV space, using depth
		FB_APPLY, // apply changes to the target
		FB_COUNT
	};


	RenderingDevice* rd;
	int64_t vertex_fmt;
	Framebuffer framebuffers[FB_COUNT];
	GpuMesh mesh;
	RID lin_sampler;

	// texture data
	Vector2i uv_space_size; // how many pixels in the target texture and the stroke texture
	Vector2i workspace_size; // how many pixels in the camera space? This is used for depth and stroke overlay
	// workspace space
	RID depth_texture;
	RID stroke_overlay_texture; // may be removed if we pass the stroke data directly into the stamp pass
	// UV space
	RID stroke_uv_texture;
	RID target_texture; // non-owned. Target texture in which we will write the accumulated UV data
	RID work_texture; // texture used to apply brushes to the target textures. The result is then copied from this to target texture
	
	// resources
	mutable std::mutex resource_mutex;
	gpu::Scene scene;
	
	// dirty flags
	bool scene_buf_dirty;
	
	
	// buffers
	RID scene_buffer;
	// sets
	RID scene_set;
	
	// pipelines
	RenderPipeline depth_prepass;
	
	// scratch
	PackedByteArray copy_buf;
	

	std::atomic<bool> pending_work;

	std::atomic<bool> initialized;
};
}

#endif // CALICO_CALICO_PAINTER_H
