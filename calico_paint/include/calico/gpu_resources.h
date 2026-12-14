#ifndef CALICO_GPU_RESOURCES_H
#define CALICO_GPU_RESOURCES_H
#include "calico/godot_types.h"
#include <godot_cpp/classes/rendering_device.hpp>

namespace calico
{
struct AttachmentInfo
{
	RenderingDevice::DataFormat fmt;
	RenderingDevice::TextureSamples samples;
	BitField<RenderingDevice::TextureUsageBits> usage;
};

struct Framebuffer
{
	RID framebuffer;
	int64_t fmt;
};

struct Pipeline
{
	RID shader;
	RID pipeline;
	bool is_valid() const { return shader.is_valid() && pipeline.is_valid(); }
};

struct RenderPipeline
{
	Pipeline pipeline;
	int64_t framebuffer_fmt;
	int64_t vertex_fmt;

	bool is_valid() const { return pipeline.is_valid(); }
};


struct GpuMesh
{
	TypedArray<RID> vertex_buffers;
	RID index_buffer;
	RID vertex_array;
	RID index_array;
	int64_t vertex_fmt;
	bool is_valid() const { return vertex_array.is_valid() && index_array.is_valid(); }
};


struct RenderPipelineCreateInfo
{
	Ref<RDShaderSPIRV> spv;
	int64_t framebuffer_fmt;
	int64_t vertex_fmt;
	RenderingDevice::TextureSamples samples;
	RenderingDevice::PolygonCullMode cull_mode;
	RenderingDevice::RenderPrimitive primitive_type;
	bool depth_test;
	bool depth_write;
	uint16_t color_attachment_count;
};

}

#endif // CALICO_GPU_RESOURCES_H
