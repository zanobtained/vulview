#pragma once

#include "VW/Types.hpp"

#include <memory>

struct GLFWwindow;

namespace VW
{

struct MaterialParams
{
  Strn name{ "default" };
  glm::vec3 base_color{ 0.78f };
  glm::vec3 emissive{ 0.0f };
  Fl32 metallic{ 0.0f };
  Fl32 roughness{ 0.55f };
  Fl32 opacity{ 1.0f };
  Fl32 normal_strength{ 1.0f };
  Strn base_texture_label{ "(none)" };
  Strn normal_texture_label{ "(none)" };
  Bool has_base_texture{ false };
  Bool has_normal_texture{ false };
};

struct ModelTransform
{
  glm::vec3 position{ 0.0f };
  glm::vec3 rotation{ 0.0f }; // Euler angles in degrees around X, Y and Z.
  glm::vec3 scale{ 1.0f };
};

struct LightTransform
{
  // Offset from the model center towards the light. A directional light only
  // needs the direction of this offset, so its length has no effect.
  glm::vec3 position{ 0.45f, 0.78f, 0.52f };
  glm::vec3 rotation{ 0.0f }; // Euler angles in degrees around X, Y and Z.
};

struct RenderSettings
{
  ModelTransform transform{ };
  LightTransform light{ };
  glm::vec3 clear_color{ 0.11f };
  Bool wireframe{ false };
  Ui32 cull_mode{ 0 }; // 0 = none, 1 = back, 2 = front
  Bool show_grid{ true };
  Fl32 grid_opacity{ 0.85f };
  glm::vec3 light_color{ 1.0f };
  Fl32 light_intensity{ 3.2f };
  Fl32 ambient_intensity{ 0.55f };
  Bool auto_rotate{ false };
  Fl32 auto_rotate_speed{ 0.6f };
};

struct SceneParams
{
  glm::mat4 view{ 1.0f };
  glm::mat4 projection{ 1.0f };
  glm::vec3 camera_position{ 0.0f };
  Fl32 time{ 0.0f };
  Fl32 aspect{ 1.0f };
};

struct RendererInfo
{
  Strn gpu_name{ };
  Ui32 api_version{ 0 };
  Bool validation_enabled{ false };
  Bool wireframe_supported{ false };
};

class Renderer
{
  public:

  Renderer();
  ~Renderer();

  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;

  Bool Init(GLFWwindow* window, Bool request_validation);
  Void Shutdown();
  Bool IsInitialized() const;

  Bool LoadModel(const Fstp& path, Strn& error);
  Void UnloadModel();
  Bool HasModel() const;

  Ui32 GetVertexCount() const;
  Ui32 GetTriangleCount() const;
  Ui32 GetSubmeshCount() const;
  Void GetBounds(glm::vec3& bounds_min, glm::vec3& bounds_max) const;

  Ui32 GetMaterialCount() const;
  MaterialParams* GetMaterial(Ui32 index);

  Bool SetMaterialBaseTexture(Ui32 index, const Fstp& path, Strn& error);
  Bool SetMaterialNormalTexture(Ui32 index, const Fstp& path, Strn& error);
  Void ClearMaterialBaseTexture(Ui32 index);
  Void ClearMaterialNormalTexture(Ui32 index);

  Bool BeginFrame(const RenderSettings& settings);
  Void DrawScene(const SceneParams& scene, const RenderSettings& settings);
  Void RenderImGui(void* draw_data);
  Void EndFrame();

  Bool WasSwapchainRecreated();
  Ui32 GetSwapchainImageCount() const;

  const RendererInfo& GetInfo() const;

  // Raw Vulkan handles, exposed for third-party integrations (ImGui backend).
  Void* GetVulkanInstance() const;
  Void* GetVulkanPhysicalDevice() const;
  Void* GetVulkanDevice() const;
  Void* GetVulkanQueue() const;
  Ui32 GetVulkanQueueFamily() const;
  int GetSwapchainFormat() const;
  int GetDepthFormat() const;

  private:

  struct Impl;
  std::unique_ptr<Impl> m_impl{ };
};

}
