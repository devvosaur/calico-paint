#include "calico/gpu_data.h"
#include <godot_cpp/core/math.hpp>
namespace calico::gpu
{

void store_transform(const Transform3D& i_transform, float(&o_mat)[16])
{
	o_mat[0] = i_transform.basis.rows[0][0];
	o_mat[1] = i_transform.basis.rows[1][0];
	o_mat[2] = i_transform.basis.rows[2][0];
	o_mat[3] = 0.f;
	o_mat[4] = i_transform.basis.rows[0][1];
	o_mat[5] = i_transform.basis.rows[1][1];
	o_mat[6] = i_transform.basis.rows[2][1];
	o_mat[7] = 0.f;
	o_mat[8] = i_transform.basis.rows[0][2]; 
	o_mat[9] = i_transform.basis.rows[1][2];
	o_mat[10] = i_transform.basis.rows[2][2];
	o_mat[11] = 0.f;
	o_mat[12] = i_transform.origin.x;
	o_mat[13] = i_transform.origin.y;
	o_mat[14] = i_transform.origin.z;
	o_mat[15] = 1.f;
}

void store_projection(const Projection& i_projection, float(&o_mat)[16])
{
	for (int i = 0; i < 4; ++i)
	{
		const int col = i * 4;
		for (int j = 0; j < 4; ++j)
		{
			o_mat[col + j] = i_projection.columns[i][j];
		}
	}
}

String get_shader_path(const String& i_shader_name)
{
	static const String sh_dir = SHADER_DIR;
	return vformat("%s/%s.glsl", sh_dir, i_shader_name);
}

static inline int16_t to_int16(float t)
{
	using namespace godot;
	return int16_t(Math::round(Math::clamp(t, -1.f, 1.f) * 32767));
}
uint32_t pack_snorm2x16(float x, float y)
{
	return uint32_t(uint16_t(to_int16(x))) | (uint32_t(uint16_t(to_int16(y))) << 16);
}

}
