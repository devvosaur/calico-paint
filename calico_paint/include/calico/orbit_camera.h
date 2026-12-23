#ifndef CALICO_ORBIT_CAMERA_H
#define CALICO_ORBIT_CAMERA_H
#include "calico/godot_types.h"

namespace calico
{

class OrbitCamera
{
public:
	OrbitCamera() {}
	OrbitCamera(Vector3 i_camera_pos, Vector3 i_target);
	// orbit around target with (yaw, pitch)
	void orbit(Vector2 delta);
	// pan on current camera plane
	void pan(Vector2 delta);
	// zoom
	void zoom(float amount);
	Transform3D transform() const;
	Basis basis() const { return Basis{ quat }; }
private:
	Vector3 target = Vector3{ 0.f, 0.f, 0.f };
	float r = 0.f;
	Quaternion quat = Quaternion{};

};
}

#endif // CALICO_ORBIT_CAMERA_H
