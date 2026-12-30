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

layout(location = 0) in vec2 v_ndc;
layout(location = 0) out vec4 out_color;

// Coverage in [0, 1] of a line 'cell_distance' cells away, given the
// screen-space footprint of one cell along that axis (cells per pixel).
// Every line uses this same function, so all lines share one pixel thickness
// regardless of their orientation or family.
float LineCoverage(float cell_distance, float cells_per_pixel)
{
  float distance_pixels = abs(cell_distance) / cells_per_pixel;

  return clamp(1.0 - distance_pixels, 0.0, 1.0);
}

void main()
{
  vec4 far_point = scene.inv_view_proj * vec4(v_ndc, 1.0, 1.0);

  far_point.xyz /= far_point.w;

  vec3 ro = scene.camera_pos.xyz;
  vec3 rd = normalize(far_point.xyz - ro);

  if (abs(rd.y) < 0.00001)
  {
    discard;
  }

  float t = (scene.grid_plane.y - ro.y) / rd.y;

  if (t <= 0.0)
  {
    discard;
  }

  vec3 world_pos = ro + rd * t;
  vec4 clip = scene.view_proj * vec4(world_pos, 1.0);

  if (clip.w <= 0.0)
  {
    discard;
  }

  float depth = clip.z / clip.w;

  if (depth < 0.0 || depth > 1.0)
  {
    discard;
  }

  vec2 center = scene.grid_plane.xz;
  float cell = scene.grid_plane.w;
  vec2 coord = (world_pos.xz - center) / cell;

  // Screen-space footprint of one grid cell (cells per pixel) along each axis.
  vec2 dx = dFdx(coord);
  vec2 dy = dFdy(coord);
  vec2 grad = max(
    vec2(length(vec2(dx.x, dy.x)), length(vec2(dx.y, dy.y))),
    vec2(0.000001)
  );

  // Fade repeating line families out before their spacing approaches pixel
  // size, otherwise they alias into doubled "ghost" lines along the grid.
  vec2 minor_lod = 1.0 - smoothstep(vec2(0.25), vec2(0.5), grad);
  vec2 major_lod = 1.0 - smoothstep(vec2(0.25), vec2(0.5), grad * 0.1);

  vec2 minor_cell = abs(fract(coord - 0.5) - 0.5);
  vec2 minor_cov = vec2(
    LineCoverage(minor_cell.x, grad.x),
    LineCoverage(minor_cell.y, grad.y)
  ) * minor_lod;

  vec2 major_coord = coord * 0.1;
  vec2 major_cell = abs(fract(major_coord - 0.5) - 0.5) * 10.0;
  vec2 major_cov = vec2(
    LineCoverage(major_cell.x, grad.x),
    LineCoverage(major_cell.y, grad.y)
  ) * major_lod;

  // The two center lines of the grid use the exact same thickness as the rest.
  vec2 center_cov = vec2(
    LineCoverage(coord.x, grad.x),
    LineCoverage(coord.y, grad.y)
  );

  float minor = max(minor_cov.x, minor_cov.y);
  float major = max(major_cov.x, major_cov.y);
  float center_lines = max(center_cov.x, center_cov.y);

  float fade_distance = length(world_pos.xz - center);
  float fade = 1.0 - smoothstep(scene.grid_fade.x, scene.grid_fade.y, fade_distance);

  vec3 color = vec3(0.64);
  float alpha = minor * 0.30;

  if ((major * 0.60) > alpha)
  {
    alpha = major * 0.60;
  }

  if ((center_lines * 0.90) > alpha)
  {
    color = vec3(0.96);
    alpha = center_lines * 0.90;
  }

  alpha *= fade * scene.grid_fade.z;

  if (alpha < 0.002)
  {
    discard;
  }

  gl_FragDepth = depth;

  out_color = vec4(color, alpha);
}
