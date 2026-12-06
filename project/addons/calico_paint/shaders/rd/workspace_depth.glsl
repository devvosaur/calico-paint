#[vertex]
#version 450
#include "res://addons/calico_paint/shaders/rd/data/scene.glslinc"

layout(set=0, binding=0, std430) readonly buffer SceneBuffer
{
    Scene scene; 
};

layout(location=0) in vec3 vertex;

void main()
{
    mat4 mvp = scene.projection * scene.view * scene.model;
    gl_Position = mvp * vec4(vertex, 1.f);
}
