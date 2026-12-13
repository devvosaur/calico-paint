#[vertex]
#version 450
#include "res://addons/calico_paint/shaders/rd/shader_data_model"
#include "res://addons/calico_paint/shaders/rd/shader_structs"

layout(set=SET_WORLD, binding=BIND_WORLD_SCENE, std430) readonly buffer SceneBuffer
{
    Scene scene; 
};

layout(location=VERT_ATTR_POSITION) in vec3 vertex;

void main()
{
    mat4 mvp = scene.projection * scene.view * scene.model;
    gl_Position = mvp * vec4(vertex, 1.f);
}
