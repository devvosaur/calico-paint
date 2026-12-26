shader_type spatial;
render_mode unshaded, depth_test_disabled, cull_disabled, wireframe;

uniform vec3 line_color = vec3(.77f);
uniform float alpha = .4f;
void vertex() 
{
	POSITION = vec4(2.f * UV - 1.f, 0., 1.f);
}

void fragment() 
{
	ALBEDO = line_color;
	ALPHA = alpha;
}
