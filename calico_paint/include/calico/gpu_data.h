#ifndef CALICO_GPU_DATA_H
#define CALICO_GPU_DATA_H
#include <cstdint>
#include <type_traits>
#include "calico/godot_types.h"
#define REQUIRE_PODLIKE(m_type) \
	static_assert(std::is_trivially_constructible_v<m_type>, #m_type " must be trivially constructible"); \
	static_assert(std::is_trivially_copyable_v<m_type>, #m_type " must be trivially copyable"); \
	static_assert(std::is_standard_layout_v<m_type>, #m_type " must be std layout"); \
	static_assert(std::is_trivially_destructible_v<m_type>, #m_type " must be trivially destructible");  // this should be unnecessary as it should be handle by the trivially copyable class requirements: https://en.cppreference.com/cpp/language/classes#Trivially_copyable_class

// CPU-side structs for std430 layouts
namespace calico::gpu
{
static_assert(sizeof(float) == 4, "expecting 4 byte floats");
static_assert(sizeof(uint32_t) == sizeof(int32_t) && sizeof(int32_t) == 4, "expecting 4 bytes (un)signed ints");

struct alignas(16) mat4
{
	float m[16];
};
REQUIRE_PODLIKE(mat4)

struct alignas(8) ivec2 { int32_t x, y; };
struct alignas(8) uvec2 { uint32_t x, y; };
struct alignas(8) vec2 { float x, y; };
struct alignas(16) vec4 { float x, y, z, w; };

REQUIRE_PODLIKE(ivec2)
REQUIRE_PODLIKE(vec2)
REQUIRE_PODLIKE(vec4)
using uint = uint32_t;

static_assert(sizeof(ivec2) == sizeof(Vector2i), "vec type matching size required");

#include "shader_structs"

REQUIRE_PODLIKE(Scene)
REQUIRE_PODLIKE(StrokeSegment)
REQUIRE_PODLIKE(StrokeBatchInfo)
REQUIRE_PODLIKE(Brush)

void store_transform(const Transform3D& i_transform, float(&o_mat)[16]);
void store_projection(const Projection& i_projection, float(&o_mat)[16]);

String get_shader_path(const String& i_shader_name);

uint32_t pack_snorm2x16(float x, float y);

inline Color as_color(const vec4& v) { return Color{ v.x, v.y, v.z, v.w }; }
}

#endif // CALICO_GPU_DATA_H
