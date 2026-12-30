#include "VW/Camera.hpp"

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

namespace VW
{

namespace
{

constexpr Fl32 PI{ 3.14159265358979323846f };

}

Void OrbitCamera::Orbit(Fl32 delta_x, Fl32 delta_y)
{
  yaw -= delta_x;
  pitch = std::clamp(pitch + delta_y, -1.5f, 1.5f);

  constexpr Fl32 TWO_PI{ PI * 2.0f };

  if (yaw > TWO_PI)
  {
    yaw -= TWO_PI;
  }
  else if (yaw < -TWO_PI)
  {
    yaw += TWO_PI;
  }
}

Void OrbitCamera::Pan(Fl32 delta_x, Fl32 delta_y, Fl32 viewport_height)
{
  if (viewport_height < 1.0f)
  {
    return;
  }

  const Fl32 world_per_pixel{
    2.0f * distance * std::tan(fov * 0.5f * (PI / 180.0f)) / viewport_height
  };

  const glm::vec3 forward{ glm::normalize(target - Position()) };
  const glm::vec3 right{ glm::normalize(glm::cross(forward, glm::vec3{ 0.0f, 1.0f, 0.0f })) };
  const glm::vec3 up{ glm::normalize(glm::cross(right, forward)) };

  target += (-right * delta_x + up * delta_y) * world_per_pixel;
}

Void OrbitCamera::Zoom(Fl32 delta)
{
  distance *= std::exp(-delta * 0.12f);
  distance = std::clamp(distance, 0.001f, 100000.0f);
}

Void OrbitCamera::Focus(const glm::vec3& bounds_min, const glm::vec3& bounds_max)
{
  target = (bounds_min + bounds_max) * 0.5f;

  const Fl32 radius{
    std::max(glm::length(bounds_max - bounds_min) * 0.5f, 0.001f)
  };

  const Fl32 half_fov{ fov * 0.5f * (PI / 180.0f) };

  distance = radius / std::max(std::sin(half_fov), 0.05f) * 1.25f;
  near_plane = std::max(distance * 0.005f, 0.001f);
  far_plane = distance * 50.0f + radius * 20.0f;
  yaw = 0.65f;
  pitch = 0.35f;
}

glm::vec3 OrbitCamera::Position() const
{
  const Fl32 cos_pitch{ std::cos(pitch) };

  const glm::vec3 offset{
    distance * cos_pitch * std::sin(yaw),
    distance * std::sin(pitch),
    distance * cos_pitch * std::cos(yaw)
  };

  return target + offset;
}

glm::mat4 OrbitCamera::ViewMatrix() const
{
  return glm::lookAt(Position(), target, glm::vec3{ 0.0f, 1.0f, 0.0f });
}

glm::mat4 OrbitCamera::ProjectionMatrix(Fl32 aspect) const
{
  if (aspect <= 0.0f)
  {
    aspect = 1.0f;
  }

  // Right handed projection with a 0..1 depth range and flipped Y axis, as
  // expected by Vulkan clip space.
  const Fl32 focal{ 1.0f / std::tan(fov * 0.5f * (PI / 180.0f)) };

  glm::mat4 projection{ 0.0f };

  projection[0][0] = focal / aspect;
  projection[1][1] = -focal;
  projection[2][2] = far_plane / (near_plane - far_plane);
  projection[2][3] = -1.0f;
  projection[3][2] = (far_plane * near_plane) / (near_plane - far_plane);

  return projection;
}

glm::mat4 OrbitCamera::ViewProjectionMatrix(Fl32 aspect) const
{
  return ProjectionMatrix(aspect) * ViewMatrix();
}

}
