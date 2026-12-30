#pragma once

#include "VW/Types.hpp"

namespace VW
{

struct Vertex
{
  glm::vec3 position{ 0.0f };
  glm::vec3 normal{ 0.0f, 1.0f, 0.0f };
  glm::vec2 uv{ 0.0f };
  glm::vec4 tangent{ 1.0f, 0.0f, 0.0f, 1.0f };
};

struct MaterialDesc
{
  Strn name{ "default" };
  glm::vec3 base_color{ 0.78f, 0.78f, 0.80f };
  glm::vec3 emissive{ 0.0f };
  Fl32 metallic{ 0.0f };
  Fl32 roughness{ 0.55f };
  Fl32 opacity{ 1.0f };
  Fstp base_color_texture{ };
  Fstp normal_texture{ };
};

struct Submesh
{
  Ui32 first_index{ 0 };
  Ui32 index_count{ 0 };
  Ui32 material{ 0 };
};

struct ModelData
{
  Darr<Vertex> vertices{ };
  Darr<Ui32> indices{ };
  Darr<Submesh> submeshes{ };
  Darr<MaterialDesc> materials{ };
  glm::vec3 bounds_min{ 0.0f };
  glm::vec3 bounds_max{ 0.0f };

  Bool IsValid() const
  {
    return (!vertices.empty()) && (!indices.empty());
  }
};

// Loads a Wavefront OBJ file together with its referenced MTL libraries.
Bool LoadOBJ(const Fstp& path, ModelData& out, Strn& error);

}
