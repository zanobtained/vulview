#version 450

layout(set = 0, binding = 0, std140) uniform Scene
{
  mat4 view_proj;
  mat4 inv_view_proj;
  vec4 camera_pos;
  vec4 light_dir;
  vec4 light_color;
  vec4 ambient_color;
  vec4 grid_plane;
  vec4 grid_fade;
} scene;

layout(push_constant) uniform Draw
{
  mat4 model;
  vec4 base_color;
  vec4 emissive;
  vec4 params;
} draw;

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in vec4 in_tangent;

layout(location = 0) out vec3 v_world_pos;
layout(location = 1) out vec3 v_normal;
layout(location = 2) out vec2 v_uv;
layout(location = 3) out vec4 v_tangent;

void main()
{
  vec4 world = draw.model * vec4(in_position, 1.0);

  v_world_pos = world.xyz;
  v_normal = mat3(draw.model) * in_normal;
  v_tangent = vec4(mat3(draw.model) * in_tangent.xyz, in_tangent.w);
  v_uv = in_uv;

  gl_Position = scene.view_proj * world;
}
