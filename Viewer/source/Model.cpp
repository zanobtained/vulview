#include "VW/Model.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>

namespace VW
{

namespace
{

template<typename Fn>
Void ForEachLine(Strv content, Fn&& fn)
{
  size_t cursor{ 0 };

  while (cursor < content.size())
  {
    size_t end{ content.find('\n', cursor) };

    if (end == Strv::npos)
    {
      end = content.size();
    }

    Strv line{ content.substr(cursor, end - cursor) };

    if ((!line.empty()) && (line.back() == '\r'))
    {
      line.remove_suffix(1);
    }

    const size_t comment{ line.find('#') };

    if (comment != Strv::npos)
    {
      line = line.substr(0, comment);
    }

    fn(line);

    cursor = end + 1;
  }
}

Bool NextToken(Strv text, size_t& cursor, Strv& token)
{
  while ((cursor < text.size()) && std::isspace(static_cast<unsigned char>(text[cursor])))
  {
    cursor++;
  }

  if (cursor >= text.size())
  {
    return false;
  }

  const size_t start{ cursor };

  while ((cursor < text.size()) && !std::isspace(static_cast<unsigned char>(text[cursor])))
  {
    cursor++;
  }

  token = text.substr(start, cursor - start);

  return true;
}

Strv TrimView(Strv text)
{
  size_t begin{ 0 };
  size_t end{ text.size() };

  while ((begin < end) && std::isspace(static_cast<unsigned char>(text[begin])))
  {
    begin++;
  }

  while ((end > begin) && std::isspace(static_cast<unsigned char>(text[end - 1])))
  {
    end--;
  }

  return text.substr(begin, end - begin);
}

Strn Lowercase(Strv text)
{
  Strn result{ text };

  for (Char& character : result)
  {
    character = static_cast<Char>(
      std::tolower(static_cast<unsigned char>(character))
    );
  }

  return result;
}

Bool ParseFloat(Strv token, Fl32& value)
{
  if (token.empty() || (token.size() >= 96))
  {
    return false;
  }

  char buffer[96]{ };
  std::memcpy(buffer, token.data(), token.size());

  char* end{ nullptr };
  const Fl32 parsed{ std::strtof(buffer, &end) };

  if (end == buffer)
  {
    return false;
  }

  value = parsed;

  return true;
}

Bool ParseInt(Strv token, int& value)
{
  if (token.empty() || (token.size() >= 96))
  {
    return false;
  }

  char buffer[96]{ };
  std::memcpy(buffer, token.data(), token.size());

  char* end{ nullptr };
  const long parsed{ std::strtol(buffer, &end, 10) };

  if (end == buffer)
  {
    return false;
  }

  value = static_cast<int>(parsed);

  return true;
}

Bool ReadFloats(Strv text, int count, Fl32* values)
{
  size_t cursor{ 0 };
  Strv token{ };

  for (int i = 0; i < count; i++)
  {
    if ((!NextToken(text, cursor, token)) || (!ParseFloat(token, values[i])))
    {
      return false;
    }
  }

  return true;
}

Bool ReadTextFile(const Fstp& path, Strn& content)
{
  std::ifstream file{ path, std::ios::binary };

  if (!file.is_open())
  {
    return false;
  }

  std::ostringstream stream{ };
  stream << file.rdbuf();
  content = stream.str();

  return true;
}

Strn NormalizeSlashes(Strv text)
{
  Strn result{ text };

  for (Char& character : result)
  {
    if (character == '\\')
    {
      character = '/';
    }
  }

  return result;
}

Fstp ResolveRelativePath(
  Strv raw, const Fstp& primary_directory, const Fstp& fallback_directory
)
{
  Fstp path{ NormalizeSlashes(raw) };

  if (path.is_absolute() || primary_directory.empty())
  {
    return path;
  }

  std::error_code error{ };
  Fstp primary{ primary_directory/path };

  if (std::filesystem::exists(primary, error))
  {
    return primary;
  }

  if (!fallback_directory.empty())
  {
    Fstp fallback{ fallback_directory/path };

    if (std::filesystem::exists(fallback, error))
    {
      return fallback;
    }
  }

  return primary;
}

// Texture statements may carry option flags (e.g. "-s 1 1 1 -bm 0.5 map.png").
// This strips them and returns whatever remains as the texture path.
Strn ExtractTexturePath(Strv rest)
{
  size_t cursor{ 0 };
  Strv token{ };
  Strn path{ };
  int skip_arguments{ 0 };

  while (NextToken(rest, cursor, token))
  {
    if (skip_arguments > 0)
    {
      skip_arguments--;

      continue;
    }

    if ((token.size() >= 2) && (token[0] == '-') && std::isalpha(static_cast<unsigned char>(token[1])))
    {
      const Strn option{ Lowercase(token) };

      if ((option == "-o") || (option == "-s") || (option == "-t"))
      {
        skip_arguments = 3;
      }
      else if (option == "-mm")
      {
        skip_arguments = 2;
      }
      else
      {
        skip_arguments = 1;
      }

      continue;
    }

    if (!path.empty())
    {
      path.push_back(' ');
    }

    path.append(token);
  }

  return path;
}

Void ParseMTL(
  const Fstp& mtl_path, const Fstp& obj_directory,
  Umap<Strn, Ui32>& material_index, Darr<MaterialDesc>& materials
)
{
  Strn content{ };

  if (!ReadTextFile(mtl_path, content))
  {
    VW_WARN("Could not open material library '{}'.", mtl_path.generic_string());

    return;
  }

  const Fstp mtl_directory{ mtl_path.parent_path() };

  Umap<Ui32, Fl32> shininess{ };
  Umap<Ui32, Bool> roughness_set{ };
  Ui32 current{ 0xFFFFFFFFu };

  ForEachLine(
    content,
    [&](Strv line) -> Void{
      size_t cursor{ 0 };
      Strv keyword{ };

      if (!NextToken(line, cursor, keyword))
      {
        return;
      }

      const Strn key{ Lowercase(keyword) };
      const Strv rest{ TrimView(line.substr(cursor)) };

      if (key == "newmtl")
      {
        if (rest.empty())
        {
          return;
        }

        const Strn name{ rest };
        auto found{ material_index.find(name) };

        if (found != material_index.end())
        {
          current = found->second;
        }
        else
        {
          current = static_cast<Ui32>(materials.size());
          materials.push_back(MaterialDesc{ });
          material_index[name] = current;
        }

        MaterialDesc fresh{ };
        fresh.name = name;
        materials[current] = fresh;
        roughness_set[current] = false;

        return;
      }

      if ((current == 0xFFFFFFFFu) || (current >= materials.size()))
      {
        return;
      }

      MaterialDesc& material{ materials[current] };

      if (key == "kd")
      {
        Fl32 values[3]{ };
        size_t value_cursor{ 0 };
        Strv token{ };
        Bool ok{ true };

        for (int i = 0; i < 3; i++)
        {
          ok = ok && NextToken(rest, value_cursor, token) &&
          ParseFloat(token, values[i]);
        }

        if (ok)
        {
          material.base_color = { values[0], values[1], values[2] };
        }
      }
      else if (key == "ke")
      {
        Fl32 values[3]{ };
        size_t value_cursor{ 0 };
        Strv token{ };
        Bool ok{ true };

        for (int i = 0; i < 3; i++)
        {
          ok = ok && NextToken(rest, value_cursor, token) &&
          ParseFloat(token, values[i]);
        }

        if (ok)
        {
          material.emissive = { values[0], values[1], values[2] };
        }
      }
      else if (key == "ns")
      {
        Fl32 value{ };

        if (ReadFloats(rest, 1, &value))
        {
          shininess[current] = value;
        }
      }
      else if (key == "pr")
      {
        Fl32 value{ };

        if (ReadFloats(rest, 1, &value))
        {
          material.roughness = std::clamp(value, 0.04f, 1.0f);
          roughness_set[current] = true;
        }
      }
      else if (key == "pm")
      {
        Fl32 value{ };

        if (ReadFloats(rest, 1, &value))
        {
          material.metallic = std::clamp(value, 0.0f, 1.0f);
        }
      }
      else if (key == "d")
      {
        Fl32 value{ };

        if (ReadFloats(rest, 1, &value))
        {
          material.opacity = std::clamp(value, 0.0f, 1.0f);
        }
      }
      else if (key == "tr")
      {
        Fl32 value{ };

        if (ReadFloats(rest, 1, &value))
        {
          material.opacity = std::clamp(1.0f - value, 0.0f, 1.0f);
        }
      }
      else if (key == "map_kd")
      {
        const Strn raw{ ExtractTexturePath(rest) };

        if (!raw.empty())
        {
          material.base_color_texture = ResolveRelativePath(
            raw, mtl_directory, obj_directory
          );
        }
      }
      else if (
        (key == "map_bump") || (key == "bump") || (key == "norm") ||
        (key == "map_normal")
      )
      {
        const Strn raw{ ExtractTexturePath(rest) };

        if (!raw.empty())
        {
          material.normal_texture = ResolveRelativePath(
            raw, mtl_directory, obj_directory
          );
        }
      }
    }
  );

  for (const auto& [index, value] : shininess)
  {
    if ((index < materials.size()) && (!roughness_set[index]))
    {
      const Fl32 roughness{
        std::sqrt(2.0f / (std::max(value, 1.0f) + 2.0f))
      };

      materials[index].roughness = std::clamp(roughness, 0.06f, 1.0f);
    }
  }
}

struct VertexKey
{
  int position{ 0 };
  int uv{ -1 };
  int normal{ -1 };

  Bool operator==(const VertexKey& other) const
  {
    return (position == other.position) && (uv == other.uv) &&
    (normal == other.normal);
  }
};

struct VertexKeyHash
{
  size_t operator()(const VertexKey& key) const
  {
    size_t hash{ static_cast<size_t>(key.position) * 73856093u };

    hash ^= static_cast<size_t>(key.uv + 2) * 19349663u;
    hash ^= static_cast<size_t>(key.normal + 2) * 83492791u;

    return hash;
  }
};

Bool ResolveIndex(int value, int count, int& resolved)
{
  if (value == 0)
  {
    return false;
  }

  resolved = (value > 0) ? (value - 1) : (count + value);

  return (resolved >= 0) && (resolved < count);
}

Bool ParseCorner(
  Strv token, int position_count, int uv_count, int normal_count,
  VertexKey& key
)
{
  Strv parts[3]{ };
  int part_count{ 0 };
  size_t start{ 0 };

  while (part_count < 3)
  {
    const size_t slash{ token.find('/', start) };

    if (slash == Strv::npos)
    {
      parts[part_count++] = token.substr(start);

      break;
    }

    parts[part_count++] = token.substr(start, slash - start);
    start = slash + 1;
  }

  int position{ 0 };

  if ((!ParseInt(parts[0], position)) || (position == 0))
  {
    return false;
  }

  if (!ResolveIndex(position, position_count, key.position))
  {
    return false;
  }

  key.uv = -1;
  key.normal = -1;

  if ((part_count >= 2) && (!parts[1].empty()))
  {
    int uv{ 0 };

    if ((!ParseInt(parts[1], uv)) || (uv == 0))
    {
      return false;
    }

    if (!ResolveIndex(uv, uv_count, key.uv))
    {
      return false;
    }
  }

  if ((part_count >= 3) && (!parts[2].empty()))
  {
    int normal{ 0 };

    if ((!ParseInt(parts[2], normal)) || (normal == 0))
    {
      return false;
    }

    if (!ResolveIndex(normal, normal_count, key.normal))
    {
      return false;
    }
  }

  return true;
}

}

Bool LoadOBJ(const Fstp& path, ModelData& out, Strn& error)
{
  Strn content{ };

  if (!ReadTextFile(path, content))
  {
    error = std::format("Could not open '{}'.", path.generic_string());

    return false;
  }

  const Fstp obj_directory{ path.parent_path() };

  ModelData model{ };
  model.materials.push_back(MaterialDesc{ });

  Umap<Strn, Ui32> material_index{ };
  material_index["default"] = 0;

  // Pass one: load every referenced material library so 'usemtl' can resolve
  // names no matter where in the file it shows up.
  ForEachLine(
    content,
    [&](Strv line) -> Void{
      size_t cursor{ 0 };
      Strv keyword{ };

      if (!NextToken(line, cursor, keyword))
      {
        return;
      }

      if (Lowercase(keyword) != "mtllib")
      {
        return;
      }

      const Strv rest{ TrimView(line.substr(cursor)) };

      if (rest.empty())
      {
        return;
      }

      const Fstp whole{ ResolveRelativePath(rest, obj_directory, Fstp{ }) };

      std::error_code exists_error{ };

      if (std::filesystem::exists(whole, exists_error))
      {
        ParseMTL(whole, obj_directory, material_index, model.materials);

        return;
      }

      size_t token_cursor{ 0 };
      Strv token{ };

      while (NextToken(rest, token_cursor, token))
      {
        ParseMTL(
          ResolveRelativePath(token, obj_directory, Fstp{ }), obj_directory,
          material_index, model.materials
        );
      }
    }
  );

  Darr<glm::vec3> positions{ };
  Darr<glm::vec2> texcoords{ };
  Darr<glm::vec3> normals{ };

  Umap<VertexKey, Ui32, VertexKeyHash> vertex_map{ };
  Darr<Bool> missing_normal{ };
  Ui32 current_material{ 0 };

  auto find_or_create_material{
    [&](Strv name) -> Ui32{
      if (name.empty())
      {
        return 0;
      }

      const Strn key{ name };
      auto found{ material_index.find(key) };

      if (found != material_index.end())
      {
        return found->second;
      }

      const Ui32 index{ static_cast<Ui32>(model.materials.size()) };

      model.materials.push_back(MaterialDesc{ });
      model.materials.back().name = key;
      material_index[key] = index;

      return index;
    }
  };

  // Pass two: assemble geometry.
  ForEachLine(
    content,
    [&](Strv line) -> Void{
      size_t cursor{ 0 };
      Strv keyword{ };

      if (!NextToken(line, cursor, keyword))
      {
        return;
      }

      const Strn key{ Lowercase(keyword) };
      const Strv rest{ TrimView(line.substr(cursor)) };

      if (key == "v")
      {
        Fl32 values[3]{ };

        if (ReadFloats(rest, 3, values))
        {
          positions.emplace_back(values[0], values[1], values[2]);
        }
      }
      else if (key == "vt")
      {
        Fl32 values[2]{ };

        if (ReadFloats(rest, 2, values))
        {
          texcoords.emplace_back(values[0], values[1]);
        }
      }
      else if (key == "vn")
      {
        Fl32 values[3]{ };

        if (ReadFloats(rest, 3, values))
        {
          normals.emplace_back(values[0], values[1], values[2]);
        }
      }
      else if (key == "usemtl")
      {
        current_material = find_or_create_material(rest);
      }
      else if (key == "f")
      {
        Darr<Ui32> corners{ };
        size_t token_cursor{ 0 };
        Strv token{ };
        Bool valid{ true };

        while (NextToken(rest, token_cursor, token))
        {
          VertexKey corner{ };

          if (!ParseCorner(
            token, static_cast<int>(positions.size()),
            static_cast<int>(texcoords.size()),
            static_cast<int>(normals.size()), corner
          ))
          {
            valid = false;

            break;
          }

          auto found{ vertex_map.find(corner) };

          if (found != vertex_map.end())
          {
            corners.push_back(found->second);

            continue;
          }

          Vertex vertex{ };
          vertex.position = positions[corner.position];

          if (corner.uv >= 0)
          {
            vertex.uv = texcoords[corner.uv];
          }

          Bool needs_normal{ true };

          if (corner.normal >= 0)
          {
            const glm::vec3& source_normal{ normals[corner.normal] };
            const Fl32 length_squared{ glm::dot(source_normal, source_normal) };

            if (length_squared > 1e-12f)
            {
              vertex.normal = source_normal / std::sqrt(length_squared);
              needs_normal = false;
            }
          }

          const Ui32 index{ static_cast<Ui32>(model.vertices.size()) };

          model.vertices.push_back(vertex);
          missing_normal.push_back(needs_normal);
          vertex_map.emplace(corner, index);
          corners.push_back(index);
        }

        if ((!valid) || (corners.size() < 3))
        {
          return;
        }

        for (size_t i = 1; i + 1 < corners.size(); i++)
        {
          if (
            (model.submeshes.empty()) ||
            (model.submeshes.back().material != current_material) ||
            (
              (model.submeshes.back().first_index +
              model.submeshes.back().index_count) != model.indices.size()
            )
          )
          {
            Submesh submesh{ };

            submesh.first_index = static_cast<Ui32>(model.indices.size());
            submesh.index_count = 0;
            submesh.material = current_material;
            model.submeshes.push_back(submesh);
          }

          model.indices.push_back(corners[0]);
          model.indices.push_back(corners[i]);
          model.indices.push_back(corners[i + 1]);
          model.submeshes.back().index_count += 3;
        }
      }
    }
  );

  if (model.indices.empty() || model.vertices.empty())
  {
    error = std::format("'{}' contains no triangles.", path.filename().generic_string());

    return false;
  }

  // Fill in missing normals from adjacent faces.
  Darr<glm::vec3> accumulated(model.vertices.size(), glm::vec3{ 0.0f });

  for (size_t i = 0; i + 2 < model.indices.size(); i += 3)
  {
    const Ui32 a{ model.indices[i] };
    const Ui32 b{ model.indices[i + 1] };
    const Ui32 c{ model.indices[i + 2] };

    const glm::vec3 face_normal{
      glm::cross(
        model.vertices[b].position - model.vertices[a].position,
        model.vertices[c].position - model.vertices[a].position
      )
    };

    if (missing_normal[a]) accumulated[a] += face_normal;
    if (missing_normal[b]) accumulated[b] += face_normal;
    if (missing_normal[c]) accumulated[c] += face_normal;
  }

  for (size_t i = 0; i < model.vertices.size(); i++)
  {
    if (missing_normal[i])
    {
      const glm::vec3& sum{ accumulated[i] };
      const Fl32 length_squared{ glm::dot(sum, sum) };

      model.vertices[i].normal = (length_squared > 1e-16f) ?
      (sum / std::sqrt(length_squared)) :
      glm::vec3{ 0.0f, 1.0f, 0.0f };
    }
  }

  // Generate tangents from positions and UVs.
  Darr<glm::vec3> tangents(model.vertices.size(), glm::vec3{ 0.0f });
  Darr<glm::vec3> bitangents(model.vertices.size(), glm::vec3{ 0.0f });

  for (size_t i = 0; i + 2 < model.indices.size(); i += 3)
  {
    const Ui32 a{ model.indices[i] };
    const Ui32 b{ model.indices[i + 1] };
    const Ui32 c{ model.indices[i + 2] };

    const glm::vec3 edge1{ model.vertices[b].position - model.vertices[a].position };
    const glm::vec3 edge2{ model.vertices[c].position - model.vertices[a].position };
    const glm::vec2 delta1{ model.vertices[b].uv - model.vertices[a].uv };
    const glm::vec2 delta2{ model.vertices[c].uv - model.vertices[a].uv };

    const Fl32 determinant{ delta1.x * delta2.y - delta2.x * delta1.y };

    if (std::fabs(determinant) < 1e-12f)
    {
      continue;
    }

    const Fl32 inverse{ 1.0f / determinant };
    const glm::vec3 tangent{ (edge1 * delta2.y - edge2 * delta1.y) * inverse };
    const glm::vec3 bitangent{ (edge2 * delta1.x - edge1 * delta2.x) * inverse };

    tangents[a] += tangent;
    tangents[b] += tangent;
    tangents[c] += tangent;
    bitangents[a] += bitangent;
    bitangents[b] += bitangent;
    bitangents[c] += bitangent;
  }

  for (size_t i = 0; i < model.vertices.size(); i++)
  {
    Vertex& vertex{ model.vertices[i] };
    const glm::vec3 normal{ vertex.normal };

    glm::vec3 tangent{ tangents[i] - normal * glm::dot(normal, tangents[i]) };

    if (glm::dot(tangent, tangent) < 1e-12f)
    {
      tangent = glm::cross(normal, glm::vec3{ 0.0f, 1.0f, 0.0f });

      if (glm::dot(tangent, tangent) < 1e-12f)
      {
        tangent = glm::cross(normal, glm::vec3{ 1.0f, 0.0f, 0.0f });
      }
    }

    tangent = glm::normalize(tangent);

    const Fl32 handedness{
      glm::dot(glm::cross(normal, tangent), bitangents[i]) < 0.0f ? -1.0f : 1.0f
    };

    vertex.tangent = glm::vec4{ tangent, handedness };
  }

  // Bounding box.
  glm::vec3 bounds_min{ model.vertices[0].position };
  glm::vec3 bounds_max{ model.vertices[0].position };

  for (const Vertex& vertex : model.vertices)
  {
    bounds_min = glm::min(bounds_min, vertex.position);
    bounds_max = glm::max(bounds_max, vertex.position);
  }

  model.bounds_min = bounds_min;
  model.bounds_max = bounds_max;

  // Drop material slots that no submesh references so the UI only lists
  // materials the model actually uses.
  {
    Darr<Ui32> remap(model.materials.size(), std::numeric_limits<Ui32>::max());
    Darr<MaterialDesc> used_materials{ };

    for (Submesh& submesh : model.submeshes)
    {
      if (remap[submesh.material] == std::numeric_limits<Ui32>::max())
      {
        remap[submesh.material] = static_cast<Ui32>(used_materials.size());
        used_materials.push_back(std::move(model.materials[submesh.material]));
      }

      submesh.material = remap[submesh.material];
    }

    model.materials = std::move(used_materials);
  }

  out = std::move(model);

  return true;
}

}
