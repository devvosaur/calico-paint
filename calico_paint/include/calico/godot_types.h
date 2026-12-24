#ifndef CALICO_GODOT_TYPES_H
#define CALICO_GODOT_TYPES_H
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/templates/local_vector.hpp>
#include <godot_cpp/variant/vector2i.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/basis.hpp>
#include <godot_cpp/variant/quaternion.hpp>
#include <godot_cpp/variant/projection.hpp>

namespace godot 
{ 
class RenderingDevice; 
class Object;
class RefCounted;
class Resource;
class Node;
class Camera3D;
class Viewport;
class SubViewportContainer;
class MeshInstance3D;
class Mesh;
class ArrayMesh;
class Texture2D;
class Texture2DRD;
class String;
class StringName;
class ObjectID;
class Variant;
class Callable;
class RDShaderSPIRV;
template <typename T>
class Ref;
template <typename T>
class BitField;

class InputEvent;
class InputEventMouseButton;
class InputEventMouseMotion;
enum MouseButton;
class Dictionary;
class Array;

class RDUniform;
}

namespace calico
{
	
using godot::RID;
using godot::LocalVector;
using godot::RenderingDevice;
using godot::Vector2i;
using godot::Vector2;
using godot::Vector3;
using godot::Color;
using godot::Quaternion;
using godot::Transform3D;
using godot::Basis;
using godot::Projection;
using godot::Object;
using godot::RefCounted;
using godot::Resource;
using godot::Node;
using godot::Camera3D;
using godot::Viewport;
using godot::SubViewportContainer;
using godot::MeshInstance3D;
using godot::Mesh;
using godot::ArrayMesh;
using godot::Texture2D;
using godot::Texture2DRD;
template <typename T>
using Ref = godot::Ref<T>;
template <typename T>
using TypedArray = godot::TypedArray<T>;

using godot::PackedVector2Array;
using godot::PackedVector3Array;
using godot::PackedInt32Array;
using godot::PackedByteArray;
using godot::PackedFloat32Array;
using godot::PackedColorArray;
using godot::PackedStringArray;
using godot::String;
using godot::StringName;
using godot::ObjectID;
using godot::Variant;
using godot::Callable;
using godot::RDShaderSPIRV;

template<typename T>
using BitField = godot::BitField<T>;


using godot::InputEvent;
using godot::InputEventMouseButton;
using godot::InputEventMouseMotion;
using godot::MouseButton;
using godot::Dictionary;
using godot::Array;

using godot::RDUniform;
}

#endif  // CALICO_GODOT_TYPES_H
