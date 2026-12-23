#include "calico/orbit_camera.h"

using namespace godot;
namespace calico
{
OrbitCamera::OrbitCamera(Vector3 i_camera_pos, Vector3 i_target)
	: target{ i_target }
	, r{ i_target.distance_to(i_camera_pos)}
	, quat{ Basis::looking_at(i_target - i_camera_pos, Vector3::UP).get_rotation_quaternion() }
{
}

void OrbitCamera::orbit(Vector2 delta)
{
	// rotation is relative
	const Quaternion delta_yaw{ Vector3::UP, -delta.x };
	const Quaternion delta_pitch{ Vector3::RIGHT, -delta.y };
	
	// composition: (local) pitch then current rotation, then yaw
	quat = delta_yaw * quat * delta_pitch;
	quat.normalize();
}
void OrbitCamera::zoom(float steps)
{
	constexpr float factor = 1.15f;
	r = Math::max(r * Math::pow(factor, steps), 1e-3f);
}

void OrbitCamera::pan(Vector2 delta)
{
	const Vector3 side = quat.xform(Vector3::RIGHT);
	const Vector3 up = quat.xform(Vector3::UP);
	
	// target is moved relative to the camera
	// +delta.y since 2D coordinates have Y that points downwards
	target -= delta.x * side * r;
	target += delta.y * up * r;
}

Transform3D OrbitCamera::transform() const
{
	const Vector3 back = quat.xform(Vector3::BACK);
	return Transform3D{ Basis{ quat }, back * r + target };
}
}
