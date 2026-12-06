#ifndef CALICO_GPU_DATA_H
#define CALICO_GPU_DATA_H
#include <cstdint>
#include <type_traits>
#include <bit>
#include <algorithm>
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

struct alignas(16) Mat4
{
	float m[16];
};
REQUIRE_PODLIKE(Mat4)


template <typename T, std::size_t N>
struct alignas(std::min(std::bit_ceil(sizeof(T) * N), std::size_t{ 16 })) TVecN
{
	T p[N];
};
using Vec2i = TVecN<int32_t, 2>;
using Vec4f = TVecN<float, 4>;
static_assert(sizeof(Vec2i) == sizeof(Vector2i), "vec type matching size required");

struct alignas(16) Scene
{
	Mat4 projection;
	Mat4 view;
	Mat4 model;
	Vec2i workspace_size;
	Vec2i uv_space_size;
};

REQUIRE_PODLIKE(Scene)

void store_transform(const Transform3D& i_transform, float(&o_mat)[16]);
void store_projection(const Projection& i_projection, float(&o_mat)[16]);

String get_shader_path(const String& i_shader_name);
}

#endif // CALICO_GPU_DATA_H
