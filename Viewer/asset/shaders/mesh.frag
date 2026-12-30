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

layout(set = 0, binding = 1) uniform sampler2D base_tex;
layout(set = 0, binding = 2) uniform sampler2D normal_tex;

layout(push_constant) uniform Draw
{
  mat4 model;
  vec4 base_color;
  vec4 emissive;
  vec4 params;
} draw;

layout(location = 0) in vec3 v_world_pos;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec2 v_uv;
layout(location = 3) in vec4 v_tangent;

layout(location = 0) out vec4 out_color;

const float PI = 3.14159265359;

void main()
{
  float metallic = clamp(draw.params.x, 0.0, 1.0);
  float roughness = clamp(draw.params.y, 0.04, 1.0);
  float normal_strength = draw.params.z;
  int flags = int(draw.params.w + 0.5);

  vec3 albedo = pow(draw.base_color.rgb, vec3(2.2));
  float alpha = draw.base_color.a;

  if ((flags & 1) != 0)
  {
    vec4 texel = texture(base_tex, v_uv);

    albedo *= pow(texel.rgb, vec3(2.2));
    alpha *= texel.a;
  }

  vec3 N = normalize(v_normal);

  if ((flags & 2) != 0)
  {
    vec3 sampled = texture(normal_tex, v_uv).xyz * 2.0 - 1.0;
    sampled.xy *= normal_strength;

    vec3 T = normalize(v_tangent.xyz - N * dot(N, v_tangent.xyz));
    vec3 B = cross(N, T) * v_tangent.w;

    N = normalize(mat3(T, B, N) * sampled);
  }

  if (!gl_FrontFacing)
  {
    N = -N;
  }

  vec3 V = normalize(scene.camera_pos.xyz - v_world_pos);
  vec3 L = normalize(scene.light_dir.xyz);
  vec3 H = normalize(V + L);

  float NdotL = max(dot(N, L), 0.0);
  float NdotV = max(dot(N, V), 0.0001);
  float NdotH = max(dot(N, H), 0.0);
  float HdotV = max(dot(H, V), 0.0);

  vec3 F0 = mix(vec3(0.04), albedo, metallic);

  float a = roughness * roughness;
  float a2 = a * a;
  float denom = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
  float D = a2 / max(PI * denom * denom, 0.0001);

  float r = roughness + 1.0;
  float k = (r * r) / 8.0;
  float Gv = NdotV / (NdotV * (1.0 - k) + k);
  float Gl = NdotL / (NdotL * (1.0 - k) + k);
  float G = Gv * Gl;

  vec3 F = F0 + (1.0 - F0) * pow(clamp(1.0 - HdotV, 0.0, 1.0), 5.0);
  vec3 specular = (D * G * F) / max(4.0 * NdotV * NdotL, 0.0001);
  vec3 diffuse = (vec3(1.0) - F) * (1.0 - metallic) * albedo / PI;

  vec3 radiance = scene.light_color.rgb;
  vec3 direct = (diffuse + specular) * radiance * NdotL;

  vec3 sky = scene.ambient_color.rgb;
  vec3 ground = sky * 0.35;
  vec3 ambient = mix(ground, sky, N.y * 0.5 + 0.5) * albedo * (1.0 - 0.5 * metallic);

  vec3 emissive = pow(draw.emissive.rgb, vec3(2.2)) * draw.emissive.w;

  vec3 color = ambient + direct + emissive;

  // ACES style filmic tonemap followed by gamma encoding.
  color = (color * (2.51 * color + 0.03)) / (color * (2.43 * color + 0.59) + 0.14);
  color = clamp(color, 0.0, 1.0);
  color = pow(color, vec3(1.0 / 2.2));

  out_color = vec4(color, clamp(alpha, 0.0, 1.0));
}
