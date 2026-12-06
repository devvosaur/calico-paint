#ifndef CALICO_SHADER_DATA_MODEL_H
#define CALICO_SHADER_DATA_MODEL_H
#include <cstdint>
namespace calico::gpu
{

namespace set
{
	enum : uint32_t 
	{
		WORLD = 0,
		BRUSH = 1, 
		PASS = 2
	};
}
// bindings
namespace world
{
	enum Binding : uint32_t
	{
		SCENE = 0,
		LIN_SAMPLER = 1
	};
}
namespace brush
{
	enum Binding : uint32_t
	{
		DATA = 0,
		TEXTURE = 1
	};
}

// per pass data

namespace stamp_uv_pass
{
	enum Binding : uint32_t
	{
		WORKSPACE_DEPTH = 0,
		WORKSPACE_STROKE_OVERLAY = 1
	};
}

namespace apply_pass
{
	enum Binding : uint32_t
	{
		TARGET_SRC = 0,
		STROKE_UV = 1
	};
}
//namespace 

}


#endif // CALICO_SHADER_DATA_MODEL_H