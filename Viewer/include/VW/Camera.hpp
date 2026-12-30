#pragma once

#include "VW/Types.hpp"

namespace VW
{

class OrbitCamera
{
  public:

  glm::vec3 target{ 0.0f };
  Fl32 distance{ 4.0f };
  Fl32 yaw{ 0.65f };
  Fl32 pitch{ 0.35f };
  Fl32 fov{ 45.0f };
  Fl32 near_plane{ 0.05f };
  Fl32 far_plane{ 200.0f };

  Void Orbit(Fl32 delta_x, Fl32 delta_y);
  Void Pan(Fl32 delta_x, Fl32 delta_y, Fl32 viewport_height);
  Void Zoom(Fl32 delta);
  Void Focus(const glm::vec3& bounds_min, const glm::vec3& bounds_max);

  glm::vec3 Position() const;
  glm::mat4 ViewMatrix() const;
  glm::mat4 ProjectionMatrix(Fl32 aspect) const;
  glm::mat4 ViewProjectionMatrix(Fl32 aspect) const;
};

}
