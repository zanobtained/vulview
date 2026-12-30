#ifndef NOMINMAX
#define NOMINMAX
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "VW/Window.hpp"
#include "VW/Renderer.hpp"
#include "VW/Camera.hpp"

#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>

#include <Windows.h>
#include <commdlg.h>
#include <objbase.h>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

namespace APP
{

using namespace VW;

namespace
{

constexpr Char MODEL_FILTER[]{
  "3D Models (*.obj)\0*.obj\0All files (*.*)\0*.*\0"
};

constexpr Char IMAGE_FILTER[]{
  "Images (*.png;*.jpg;*.jpeg;*.bmp;*.tga)\0*.png;*.jpg;*.jpeg;*.bmp;*.tga\0"
  "All files (*.*)\0*.*\0"
};

constexpr Fl32 TOAST_DURATION{ 4.0f };

Strn LowerExtension(const Fstp& path)
{
  Strn extension{ path.extension().string() };

  std::transform(
    extension.begin(), extension.end(), extension.begin(),
    [](unsigned char character) -> Char{
      return static_cast<Char>(std::tolower(character));
    }
  );

  return extension;
}

Bool IsModelFile(const Fstp& path)
{
  return LowerExtension(path) == ".obj";
}

Bool IsImageFile(const Fstp& path)
{
  const Strn extension{ LowerExtension(path) };

  return
  (extension == ".png") || (extension == ".jpg") ||
  (extension == ".jpeg") || (extension == ".bmp") ||
  (extension == ".tga");
}

Strn FormatCount(Ui32 value)
{
  Strn digits{ std::to_string(value) };
  Strn result{ };

  for (size_t i = 0; i < digits.size(); i++)
  {
    if ((i > 0) && (((digits.size() - i) % 3) == 0))
    {
      result.push_back(',');
    }

    result.push_back(digits[i]);
  }

  return result;
}

Void ImGuiCheckResult(VkResult result)
{
  if (result < 0)
  {
    VW_ERROR("ImGui Vulkan backend reported an error (VkResult {}).", static_cast<int>(result));
  }
}

Void ApplyStyle()
{
  ImGui::StyleColorsDark();

  ImGuiStyle& style{ ImGui::GetStyle() };

  style.WindowRounding = 0.0f;
  style.ChildRounding = 0.0f;
  style.FrameRounding = 0.0f;
  style.GrabRounding = 0.0f;
  style.PopupRounding = 0.0f;
  style.ScrollbarRounding = 0.0f;
  style.TabRounding = 0.0f;

  style.WindowPadding = ImVec2(14.0f, 12.0f);
  style.FramePadding = ImVec2(10.0f, 6.0f);
  style.ItemSpacing = ImVec2(8.0f, 8.0f);
  style.ItemInnerSpacing = ImVec2(6.0f, 6.0f);
  style.ScrollbarSize = 12.0f;
  style.GrabMinSize = 12.0f;
  style.WindowBorderSize = 1.0f;
  style.FrameBorderSize = 0.0f;

  ImVec4* colors{ style.Colors };
  const auto gray = [](Fl32 shade, Fl32 alpha = 1.0f) -> ImVec4
  {
    return ImVec4(shade, shade, shade, alpha);
  };

  colors[ImGuiCol_Text] = gray(0.92f);
  colors[ImGuiCol_TextDisabled] = gray(0.52f);
  colors[ImGuiCol_WindowBg] = gray(0.09f, 0.96f);
  colors[ImGuiCol_ChildBg] = gray(0.0f, 0.0f);
  colors[ImGuiCol_PopupBg] = gray(0.10f, 0.98f);
  colors[ImGuiCol_Border] = gray(0.32f, 0.90f);
  colors[ImGuiCol_BorderShadow] = gray(0.0f, 0.0f);
  colors[ImGuiCol_FrameBg] = gray(0.17f, 0.96f);
  colors[ImGuiCol_FrameBgHovered] = gray(0.24f);
  colors[ImGuiCol_FrameBgActive] = gray(0.30f);
  colors[ImGuiCol_TitleBg] = gray(0.09f);
  colors[ImGuiCol_TitleBgActive] = gray(0.14f);
  colors[ImGuiCol_TitleBgCollapsed] = gray(0.08f, 0.75f);
  colors[ImGuiCol_MenuBarBg] = gray(0.09f, 0.96f);
  colors[ImGuiCol_ScrollbarBg] = gray(0.06f, 0.60f);
  colors[ImGuiCol_ScrollbarGrab] = gray(0.32f, 0.85f);
  colors[ImGuiCol_ScrollbarGrabHovered] = gray(0.42f, 0.95f);
  colors[ImGuiCol_ScrollbarGrabActive] = gray(0.52f);
  colors[ImGuiCol_CheckMark] = gray(0.95f);
  colors[ImGuiCol_SliderGrab] = gray(0.72f);
  colors[ImGuiCol_SliderGrabActive] = gray(0.92f);
  colors[ImGuiCol_Button] = gray(0.20f);
  colors[ImGuiCol_ButtonHovered] = gray(0.30f);
  colors[ImGuiCol_ButtonActive] = gray(0.40f);
  colors[ImGuiCol_Header] = gray(0.28f, 0.90f);
  colors[ImGuiCol_HeaderHovered] = gray(0.36f, 0.95f);
  colors[ImGuiCol_HeaderActive] = gray(0.44f);
  colors[ImGuiCol_Separator] = gray(0.30f, 0.85f);
  colors[ImGuiCol_SeparatorHovered] = gray(0.45f, 0.95f);
  colors[ImGuiCol_SeparatorActive] = gray(0.62f);
  colors[ImGuiCol_ResizeGrip] = gray(0.30f, 0.40f);
  colors[ImGuiCol_ResizeGripHovered] = gray(0.48f, 0.80f);
  colors[ImGuiCol_ResizeGripActive] = gray(0.62f);
  colors[ImGuiCol_TabHovered] = gray(0.36f, 0.90f);
  colors[ImGuiCol_Tab] = gray(0.18f);
  colors[ImGuiCol_TabSelected] = gray(0.30f);
  colors[ImGuiCol_TabSelectedOverline] = gray(0.85f);
  colors[ImGuiCol_TabDimmed] = gray(0.14f);
  colors[ImGuiCol_TabDimmedSelected] = gray(0.24f);
  colors[ImGuiCol_TabDimmedSelectedOverline] = gray(0.60f);
  colors[ImGuiCol_PlotLines] = gray(0.80f);
  colors[ImGuiCol_PlotLinesHovered] = gray(1.0f);
  colors[ImGuiCol_PlotHistogram] = gray(0.72f);
  colors[ImGuiCol_PlotHistogramHovered] = gray(0.90f);
  colors[ImGuiCol_TableHeaderBg] = gray(0.16f);
  colors[ImGuiCol_TableBorderStrong] = gray(0.40f);
  colors[ImGuiCol_TableBorderLight] = gray(0.26f);
  colors[ImGuiCol_TableRowBg] = gray(0.0f, 0.0f);
  colors[ImGuiCol_TableRowBgAlt] = gray(1.0f, 0.04f);
  colors[ImGuiCol_TextLink] = gray(0.85f);
  colors[ImGuiCol_TextSelectedBg] = gray(0.40f, 0.50f);
  colors[ImGuiCol_DragDropTarget] = gray(0.95f, 0.90f);
  colors[ImGuiCol_NavCursor] = gray(0.85f, 0.85f);
  colors[ImGuiCol_NavWindowingHighlight] = gray(0.90f, 0.70f);
  colors[ImGuiCol_NavWindowingDimBg] = gray(0.0f, 0.40f);
  colors[ImGuiCol_ModalWindowDimBg] = gray(0.0f, 0.55f);
}

}

struct App
{
  Window window{ };
  Renderer renderer{ };
  OrbitCamera camera{ };
  RenderSettings settings{ };
  SceneParams scene{ };

  Fstp exe_dir{ };
  Fstp current_model{ };

  Ui32 selected_material{ 0 };
  Bool show_demo{ false };
  Bool show_about{ false };
  Bool enable_validation{ false };
  Bool imgui_vulkan_ready{ false };
  VkFormat imgui_color_format{ VK_FORMAT_UNDEFINED };

  Fl32 elapsed_time{ 0.0f };
  Fl32 last_time{ 0.0f };
  Fl32 fps{ 0.0f };
  Fl32 fps_accumulator{ 0.0f };
  Ui32 fps_frames{ 0 };

  Bool orbiting{ false };
  Bool panning{ false };

  Strn toast_message{ };
  Fl32 toast_timer{ 0.0f };
  Bool toast_error{ false };

  Strn window_title{ };

  Si32 smoke_limit{ 0 };
  Si32 rendered_frames{ 0 };

  // -------------------------------------------------------------------------
  // Notifications and file helpers
  // -------------------------------------------------------------------------

  Void Notify(Strv message, Bool error)
  {
    toast_message.assign(message);
    toast_timer = TOAST_DURATION;
    toast_error = error;

    if (error)
    {
      VW_ERROR("{}", message);
    }
    else
    {
      VW_INFO("{}", message);
    }
  }

  Fstp OpenFileDialog(const Char* title, const Char* filter, const Fstp& initial_dir)
  {
    Char buffer[2048]{ 0 };
    Strn initial{ initial_dir.generic_string() };

    OPENFILENAMEA dialog{ };

    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = glfwGetWin32Window(window.Handle());
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = buffer;
    dialog.nMaxFile = static_cast<DWORD>(sizeof(buffer));
    dialog.lpstrInitialDir = initial.empty() ? nullptr : initial.c_str();
    dialog.lpstrTitle = title;
    dialog.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetOpenFileNameA(&dialog) != TRUE)
    {
      return Fstp{ };
    }

    return Fstp{ buffer };
  }

  // -------------------------------------------------------------------------
  // Model and texture actions
  // -------------------------------------------------------------------------

  Void LoadModelFile(const Fstp& path)
  {
    Strn error{ };

    if (!renderer.LoadModel(path, error))
    {
      Notify(std::format("Could not load '{}': {}", path.filename().string(), error), true);

      return;
    }

    current_model = path;
    selected_material = 0;
    settings.transform = ModelTransform{ };

    glm::vec3 bounds_min{ 0.0f };
    glm::vec3 bounds_max{ 0.0f };

    renderer.GetBounds(bounds_min, bounds_max);
    camera.Focus(bounds_min, bounds_max);

    const Strn title{ std::format("3D Viewer - {}", path.filename().string()) };

    if (title != window_title)
    {
      window_title = title;
      window.SetTitle(window_title);
    }

    const Ui32 material_count{ renderer.GetMaterialCount() };

    Notify(std::format(
      "Loaded {} ({} vertices, {} triangles, {} material{})",
      path.filename().string(), FormatCount(renderer.GetVertexCount()),
      FormatCount(renderer.GetTriangleCount()), material_count,
      material_count == 1 ? "" : "s"
    ), false);
  }

  Void UnloadModel()
  {
    if (!renderer.HasModel())
    {
      return;
    }

    renderer.UnloadModel();
    current_model.clear();
    selected_material = 0;
    window_title = "3D Viewer";
    window.SetTitle(window_title);
    Notify("Model closed.", false);
  }

  Void ReloadModel()
  {
    if (current_model.empty())
    {
      return;
    }

    RenderSettings preserved{ settings };
    OrbitCamera preserved_camera{ camera };

    LoadModelFile(current_model);

    if (renderer.HasModel())
    {
      settings = preserved;
      camera = preserved_camera;
    }
  }

  Void FocusCamera()
  {
    if (!renderer.HasModel())
    {
      camera = OrbitCamera{ };

      return;
    }

    glm::vec3 bounds_min{ 0.0f };
    glm::vec3 bounds_max{ 0.0f };

    renderer.GetBounds(bounds_min, bounds_max);
    camera.Focus(bounds_min, bounds_max);
  }

  Bool ApplyTextureFile(Ui32 material_index, const Fstp& path, Bool normal_slot)
  {
    Strn error{ };
    const Bool ok{
      normal_slot ?
      renderer.SetMaterialNormalTexture(material_index, path, error) :
      renderer.SetMaterialBaseTexture(material_index, path, error)
    };

    if (!ok)
    {
      Notify(std::format("Texture error: {}", error), true);

      return false;
    }

    Notify(std::format(
      "{} set to '{}'.",
      normal_slot ? "Bump map" : "Color texture", path.filename().string()
    ), false);

    return true;
  }

  Void HandleDrop(const Darr<Strn>& dropped)
  {
    for (const Strn& entry : dropped)
    {
      const Fstp path{ Fstp{ entry } };

      if (IsModelFile(path))
      {
        LoadModelFile(path);

        return;
      }
    }

    if (renderer.HasModel() && (selected_material < renderer.GetMaterialCount()))
    {
      for (const Strn& entry : dropped)
      {
        const Fstp path{ Fstp{ entry } };

        if (IsImageFile(path))
        {
          ApplyTextureFile(selected_material, path, false);

          return;
        }
      }
    }

    Notify("Drop an .obj model, or an image with a model loaded to set its color texture.", true);
  }

  // -------------------------------------------------------------------------
  // Initialization
  // -------------------------------------------------------------------------

  Bool InitImGui()
  {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io{ ImGui::GetIO() };

    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;

    ApplyStyle();

    const Fstp font_path{ "C:\\Windows\\Fonts\\segoeui.ttf" };
    std::error_code error{ };

    if (std::filesystem::exists(font_path, error))
    {
      ImFont* font{ io.Fonts->AddFontFromFileTTF(
        font_path.string().c_str(), 17.0f
      ) };

      if (font != nullptr)
      {
        io.FontDefault = font;
      }
    }

    if (io.Fonts->Fonts.empty())
    {
      io.Fonts->AddFontDefault();
    }

    if (!ImGui_ImplGlfw_InitForVulkan(window.Handle(), true))
    {
      VW_ERROR("Failed to initialize the ImGui GLFW backend.");

      return false;
    }

    imgui_color_format = static_cast<VkFormat>(renderer.GetSwapchainFormat());

    ImGui_ImplVulkan_InitInfo info{ };

    info.ApiVersion = VK_API_VERSION_1_3;
    info.Instance = static_cast<VkInstance>(renderer.GetVulkanInstance());
    info.PhysicalDevice = static_cast<VkPhysicalDevice>(renderer.GetVulkanPhysicalDevice());
    info.Device = static_cast<VkDevice>(renderer.GetVulkanDevice());
    info.QueueFamily = renderer.GetVulkanQueueFamily();
    info.Queue = static_cast<VkQueue>(renderer.GetVulkanQueue());
    info.DescriptorPool = VK_NULL_HANDLE;
    info.DescriptorPoolSize = 64;
    info.MinImageCount = 2;
    info.ImageCount = std::max<Ui32>(renderer.GetSwapchainImageCount(), 2u);
    info.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    info.UseDynamicRendering = true;
    info.PipelineRenderingCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    info.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    info.PipelineRenderingCreateInfo.pColorAttachmentFormats = &imgui_color_format;
    info.PipelineRenderingCreateInfo.depthAttachmentFormat =
    static_cast<VkFormat>(renderer.GetDepthFormat());
    info.CheckVkResultFn = &ImGuiCheckResult;

    if (!ImGui_ImplVulkan_Init(&info))
    {
      VW_ERROR("Failed to initialize the ImGui Vulkan backend.");
      ImGui_ImplGlfw_Shutdown();

      return false;
    }

    imgui_vulkan_ready = true;

    return true;
  }

  Void ShutdownImGui()
  {
    if (imgui_vulkan_ready)
    {
      ImGui_ImplVulkan_Shutdown();
      imgui_vulkan_ready = false;
    }

    if (ImGui::GetCurrentContext() != nullptr)
    {
      ImGui_ImplGlfw_Shutdown();
      ImGui::DestroyContext();
    }
  }

  // -------------------------------------------------------------------------
  // Camera input
  // -------------------------------------------------------------------------

  Void HandleCameraInput()
  {
    ImGuiIO& io{ ImGui::GetIO() };

    if ((!orbiting) && (!panning) && (!io.WantCaptureMouse))
    {
      if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
      {
        orbiting = true;
      }
      else if (
        ImGui::IsMouseClicked(ImGuiMouseButton_Right) ||
        ImGui::IsMouseClicked(ImGuiMouseButton_Middle)
      )
      {
        panning = true;
      }
    }

    if (orbiting)
    {
      if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
      {
        orbiting = false;
      }
      else if ((io.MouseDelta.x != 0.0f) || (io.MouseDelta.y != 0.0f))
      {
        camera.Orbit(io.MouseDelta.x * 0.008f, io.MouseDelta.y * 0.008f);
      }
    }

    if (panning)
    {
      if (
        (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) &&
        (!ImGui::IsMouseDown(ImGuiMouseButton_Middle))
      )
      {
        panning = false;
      }
      else if ((io.MouseDelta.x != 0.0f) || (io.MouseDelta.y != 0.0f))
      {
        Ui32 width{ 0 };
        Ui32 height{ 0 };

        window.FramebufferSize(width, height);
        camera.Pan(io.MouseDelta.x, io.MouseDelta.y, static_cast<Fl32>(height));
      }
    }

    if ((!io.WantCaptureMouse) && (io.MouseWheel != 0.0f))
    {
      camera.Zoom(io.MouseWheel);
    }
  }

  Void UpdateFps(Fl32 delta_time)
  {
    fps_accumulator += delta_time;
    fps_frames++;

    if (fps_accumulator >= 0.5f)
    {
      fps = static_cast<Fl32>(fps_frames) / fps_accumulator;
      fps_accumulator = 0.0f;
      fps_frames = 0;
    }
  }

  // -------------------------------------------------------------------------
  // UI: menu and dialogs
  // -------------------------------------------------------------------------

  Void OpenModelDialog()
  {
    const Fstp initial_dir{
      current_model.empty() ?
      (exe_dir / "Assets") :
      current_model.parent_path()
    };
    const Fstp selected{ OpenFileDialog("Open 3D model", MODEL_FILTER, initial_dir) };

    if (!selected.empty())
    {
      LoadModelFile(selected);
    }
  }

  Void DrawMenuBar()
  {
    if (!ImGui::BeginMainMenuBar())
    {
      return;
    }

    if (ImGui::BeginMenu("File"))
    {
      if (ImGui::MenuItem("Open Model...", "Ctrl+O"))
      {
        OpenModelDialog();
      }

      if (ImGui::MenuItem("Reload Model", nullptr, false, !current_model.empty()))
      {
        ReloadModel();
      }

      if (ImGui::MenuItem("Close Model", nullptr, false, renderer.HasModel()))
      {
        UnloadModel();
      }

      ImGui::Separator();

      if (ImGui::MenuItem("Exit", "Alt+F4"))
      {
        window.RequestClose();
      }

      ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("View"))
    {
      if (ImGui::MenuItem("Focus Camera", "F"))
      {
        FocusCamera();
      }

      ImGui::MenuItem("Auto Rotate", nullptr, &settings.auto_rotate);
      ImGui::MenuItem(
        "Wireframe", nullptr, &settings.wireframe,
        renderer.GetInfo().wireframe_supported
      );
      ImGui::MenuItem("Show Grid", nullptr, &settings.show_grid);

      ImGui::Separator();

      ImGui::MenuItem("ImGui Demo", nullptr, &show_demo);

      ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Help"))
    {
      if (ImGui::MenuItem("About"))
      {
        show_about = true;
      }

      ImGui::EndMenu();
    }

    ImGui::EndMainMenuBar();
  }

  Void DrawAbout()
  {
    if (show_about)
    {
      ImGui::OpenPopup("About 3D Viewer");
      show_about = false;
    }

    if (!ImGui::BeginPopupModal(
      "About 3D Viewer", nullptr, ImGuiWindowFlags_AlwaysAutoResize
    ))
    {
      return;
    }

    const RendererInfo& info{ renderer.GetInfo() };

    ImGui::TextUnformatted("3D Viewer");
    ImGui::TextDisabled(
      "A small Vulkan 1.3 model viewer built with GLFW, GLM and Dear ImGui."
    );
    ImGui::Separator();
    ImGui::Text("GPU: %s", info.gpu_name.c_str());
    ImGui::Text(
      "Vulkan: %u.%u.%u",
      VK_API_VERSION_MAJOR(info.api_version),
      VK_API_VERSION_MINOR(info.api_version),
      VK_API_VERSION_PATCH(info.api_version)
    );
    ImGui::Text("Validation layers: %s", info.validation_enabled ? "enabled" : "disabled");
    ImGui::Text("Wireframe: %s", info.wireframe_supported ? "supported" : "unsupported");
    ImGui::Spacing();

    if (ImGui::Button("Close", ImVec2(120.0f, 0.0f)))
    {
      ImGui::CloseCurrentPopup();
    }

    ImGui::EndPopup();
  }

  // -------------------------------------------------------------------------
  // UI: material editor
  // -------------------------------------------------------------------------

  Void DrawTextureRow(const Char* title, const MaterialParams& material, Bool normal_slot)
  {
    const Bool has_texture{
      normal_slot ? material.has_normal_texture : material.has_base_texture
    };
    const Strn& label{
      normal_slot ? material.normal_texture_label : material.base_texture_label
    };

    ImGui::PushID(normal_slot ? 1 : 0);

    ImGui::TextDisabled("%s", title);
    ImGui::TextWrapped("%s", has_texture ? label.c_str() : "(no texture)");

    const Fl32 half_width{
      (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f
    };

    if (ImGui::Button("Load...", ImVec2(half_width, 0.0f)))
    {
      const Fstp initial_dir{
        current_model.empty() ?
        (exe_dir / "Assets") :
        current_model.parent_path()
      };
      const Fstp selected{ OpenFileDialog(
        normal_slot ? "Choose a bump map" : "Choose a color texture",
        IMAGE_FILTER, initial_dir
      ) };

      if (!selected.empty())
      {
        ApplyTextureFile(selected_material, selected, normal_slot);
      }
    }

    ImGui::SameLine();
    ImGui::BeginDisabled(!has_texture);

    if (ImGui::Button("Clear", ImVec2(half_width, 0.0f)))
    {
      if (normal_slot)
      {
        renderer.ClearMaterialNormalTexture(selected_material);
      }
      else
      {
        renderer.ClearMaterialBaseTexture(selected_material);
      }

      Notify(
        normal_slot ? "Bump map cleared." : "Color texture cleared.", false
      );
    }

    ImGui::EndDisabled();
    ImGui::PopID();
  }

  Void DrawMaterialSection()
  {
    ImGui::SeparatorText("Material");

    if (!renderer.HasModel())
    {
      ImGui::TextDisabled("Load a model to edit its materials.");
      ImGui::Spacing();

      return;
    }

    const Ui32 material_count{ renderer.GetMaterialCount() };

    if (selected_material >= material_count)
    {
      selected_material = 0;
    }

    if (material_count > 1)
    {
      const MaterialParams* current{ renderer.GetMaterial(selected_material) };
      const Strn preview{
        (current != nullptr) ?
        std::format("{} ({})", current->name, selected_material) :
        Strn{ "Material" }
      };

      if (ImGui::BeginCombo("Material", preview.c_str()))
      {
        for (Ui32 i = 0; i < material_count; i++)
        {
          const MaterialParams* entry{ renderer.GetMaterial(i) };
          const Bool selected{ i == selected_material };
          const Strn label{ std::format("{} ({})", entry->name, i) };

          if (ImGui::Selectable(label.c_str(), selected))
          {
            selected_material = i;
          }

          if (selected)
          {
            ImGui::SetItemDefaultFocus();
          }
        }

        ImGui::EndCombo();
      }
    }

    MaterialParams* material{ renderer.GetMaterial(selected_material) };

    if (material == nullptr)
    {
      return;
    }

    ImGui::TextDisabled("Name");
    ImGui::TextWrapped("%s", material->name.c_str());

    Fl32 base_shade{ material->base_color.r };

    if (ImGui::SliderFloat("Brightness", &base_shade, 0.0f, 1.0f, "%.2f"))
    {
      material->base_color = glm::vec3{ base_shade };
    }

    Fl32 glow{ material->emissive.r };

    if (ImGui::SliderFloat("Glow", &glow, 0.0f, 1.0f, "%.2f"))
    {
      material->emissive = glm::vec3{ glow };
    }

    ImGui::SliderFloat("Metal", &material->metallic, 0.0f, 1.0f, "%.2f");
    ImGui::SliderFloat("Roughness", &material->roughness, 0.04f, 1.0f, "%.2f");
    ImGui::SliderFloat("Opacity", &material->opacity, 0.0f, 1.0f, "%.2f");
    ImGui::SliderFloat(
      "Bump depth", &material->normal_strength, 0.0f, 3.0f, "%.2f"
    );

    DrawTextureRow("Color texture", *material, false);
    DrawTextureRow("Bump map", *material, true);
  }

  // -------------------------------------------------------------------------
  // UI: control panel
  // -------------------------------------------------------------------------

  Void DrawModelSection()
  {
    ImGui::SeparatorText("Model");

    if (!renderer.HasModel())
    {
      ImGui::TextDisabled("No model loaded.");
      ImGui::Spacing();

      if (ImGui::Button("Open Model...", ImVec2(-1.0f, 0.0f)))
      {
        OpenModelDialog();
      }

      return;
    }

    ImGui::TextWrapped("%s", current_model.filename().string().c_str());

    const Ui32 material_count{ renderer.GetMaterialCount() };
    const Ui32 submesh_count{ renderer.GetSubmeshCount() };

    ImGui::TextDisabled(
      "%s vertices  |  %s triangles",
      FormatCount(renderer.GetVertexCount()).c_str(),
      FormatCount(renderer.GetTriangleCount()).c_str()
    );
    ImGui::TextDisabled(
      "%u material%s  |  %u submesh%s  |  %s FPS",
      material_count, material_count == 1 ? "" : "s",
      submesh_count, submesh_count == 1 ? "" : "es",
      FormatCount(static_cast<Ui32>(fps + 0.5f)).c_str()
    );

    ImGui::Spacing();

    const Fl32 half_width{
      (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f
    };

    if (ImGui::Button("Open Model...", ImVec2(half_width, 0.0f)))
    {
      OpenModelDialog();
    }

    ImGui::SameLine();

    if (ImGui::Button("Reload", ImVec2(half_width, 0.0f)))
    {
      ReloadModel();
    }
  }

  Void DrawTransformSection()
  {
    ImGui::SeparatorText("Transform");

    const Bool has_model{ renderer.HasModel() };
    Fl32 move_range{ 2.0f };

    if (has_model)
    {
      glm::vec3 bounds_min{ 0.0f };
      glm::vec3 bounds_max{ 0.0f };

      renderer.GetBounds(bounds_min, bounds_max);
      move_range = std::max(glm::length(bounds_max - bounds_min), 0.1f);
    }

    ImGui::BeginDisabled(!has_model);

    ImGui::SliderFloat(
      "Position X", &settings.transform.position.x, -move_range, move_range, "%.2f"
    );
    ImGui::SliderFloat(
      "Position Y", &settings.transform.position.y, -move_range, move_range, "%.2f"
    );
    ImGui::SliderFloat(
      "Position Z", &settings.transform.position.z, -move_range, move_range, "%.2f"
    );
    ImGui::SliderFloat(
      "Rotation X", &settings.transform.rotation.x, -180.0f, 180.0f, "%.0f deg"
    );
    ImGui::SliderFloat(
      "Rotation Y", &settings.transform.rotation.y, -180.0f, 180.0f, "%.0f deg"
    );
    ImGui::SliderFloat(
      "Rotation Z", &settings.transform.rotation.z, -180.0f, 180.0f, "%.0f deg"
    );
    ImGui::SliderFloat(
      "Scale X", &settings.transform.scale.x, 0.1f, 10.0f, "%.2f"
    );
    ImGui::SliderFloat(
      "Scale Y", &settings.transform.scale.y, 0.1f, 10.0f, "%.2f"
    );
    ImGui::SliderFloat(
      "Scale Z", &settings.transform.scale.z, 0.1f, 10.0f, "%.2f"
    );

    if (ImGui::Button("Reset transform", ImVec2(-1.0f, 0.0f)))
    {
      settings.transform = ModelTransform{ };
    }

    ImGui::EndDisabled();
  }

  Void DrawCameraSection()
  {
    ImGui::SeparatorText("Camera");

    const Fl32 half_width{
      (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f
    };

    if (ImGui::Button("Reset (F)", ImVec2(half_width, 0.0f)))
    {
      FocusCamera();
    }

    ImGui::SameLine();
    ImGui::Checkbox("Auto rotate", &settings.auto_rotate);

    if (settings.auto_rotate)
    {
      ImGui::SliderFloat(
        "Rotate speed", &settings.auto_rotate_speed, 0.05f, 3.0f, "%.2f rad/s"
      );
    }

    ImGui::SliderFloat("Field of view", &camera.fov, 20.0f, 100.0f, "%.0f deg");
  }

  Void DrawRenderSection()
  {
    ImGui::SeparatorText("Rendering");

    Fl32 background_shade{ settings.clear_color.r };

    if (ImGui::SliderFloat("Background", &background_shade, 0.0f, 1.0f, "%.2f"))
    {
      settings.clear_color = glm::vec3{ background_shade };
    }

    ImGui::Checkbox("Show grid", &settings.show_grid);

    if (settings.show_grid)
    {
      ImGui::SliderFloat("Grid opacity", &settings.grid_opacity, 0.0f, 1.0f, "%.2f");
    }

    const Bool wireframe_supported{ renderer.GetInfo().wireframe_supported };

    if (!wireframe_supported)
    {
      settings.wireframe = false;
    }

    ImGui::BeginDisabled(!wireframe_supported);
    ImGui::Checkbox("Wireframe", &settings.wireframe);
    ImGui::EndDisabled();

    int cull_mode{ static_cast<int>(std::min<Ui32>(settings.cull_mode, 2u)) };
    const Char* const cull_items[]{ "All sides", "Outside only", "Inside only" };

    if (ImGui::Combo("Faces shown", &cull_mode, cull_items, 3))
    {
      settings.cull_mode = static_cast<Ui32>(std::clamp(cull_mode, 0, 2));
    }

    ImGui::SliderFloat("Light level", &settings.light_intensity, 0.0f, 8.0f, "%.2f");
    ImGui::SliderFloat("Ambient light", &settings.ambient_intensity, 0.0f, 2.0f, "%.2f");
  }

  Void DrawLightSection()
  {
    ImGui::SeparatorText("Light");
    ImGui::PushID("light");

    ImGui::SliderFloat(
      "Position X", &settings.light.position.x, -2.0f, 2.0f, "%.2f"
    );
    ImGui::SliderFloat(
      "Position Y", &settings.light.position.y, -2.0f, 2.0f, "%.2f"
    );
    ImGui::SliderFloat(
      "Position Z", &settings.light.position.z, -2.0f, 2.0f, "%.2f"
    );
    ImGui::SliderFloat(
      "Rotation X", &settings.light.rotation.x, -180.0f, 180.0f, "%.0f deg"
    );
    ImGui::SliderFloat(
      "Rotation Y", &settings.light.rotation.y, -180.0f, 180.0f, "%.0f deg"
    );
    ImGui::SliderFloat(
      "Rotation Z", &settings.light.rotation.z, -180.0f, 180.0f, "%.0f deg"
    );
    ImGui::SliderFloat("Light level", &settings.light_intensity, 0.0f, 8.0f, "%.2f");
    ImGui::SliderFloat("Ambient light", &settings.ambient_intensity, 0.0f, 2.0f, "%.2f");

    if (ImGui::Button("Reset light", ImVec2(-1.0f, 0.0f)))
    {
      settings.light = LightTransform{ };
    }

    ImGui::PopID();
  }

  Void DrawPanel()
  {
    const ImGuiViewport* viewport{ ImGui::GetMainViewport() };
    const ImVec2 work_pos{ viewport->WorkPos };
    const ImVec2 work_size{ viewport->WorkSize };
    const Fl32 margin{ 12.0f };

    ImGui::SetNextWindowPos(
      ImVec2(work_pos.x + margin, work_pos.y + margin), ImGuiCond_Always
    );
    ImGui::SetNextWindowSize(
      ImVec2(350.0f, std::max(work_size.y - margin * 2.0f, 200.0f)), ImGuiCond_Always
    );

    const ImGuiWindowFlags flags{
      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
      ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse
    };

    if (!ImGui::Begin("##controls", nullptr, flags))
    {
      ImGui::End();

      return;
    }

    ImGui::TextUnformatted("3D Viewer");
    ImGui::SameLine(ImGui::GetContentRegionMax().x - 58.0f);
    ImGui::TextDisabled("%.0f FPS", fps);

    ImGui::Spacing();

    DrawModelSection();
    DrawTransformSection();
    DrawCameraSection();
    DrawRenderSection();
    DrawLightSection();
    DrawMaterialSection();

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextDisabled("%s", renderer.GetInfo().gpu_name.c_str());

    ImGui::End();
  }

  // -------------------------------------------------------------------------
  // UI: overlays
  // -------------------------------------------------------------------------

  Void DrawOverlays()
  {
    const ImGuiViewport* viewport{ ImGui::GetMainViewport() };
    const ImVec2 work_pos{ viewport->WorkPos };
    const ImVec2 work_size{ viewport->WorkSize };

    const ImGuiWindowFlags overlay_flags{
      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
      ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
      ImGuiWindowFlags_NoMove
    };

    if (!renderer.HasModel())
    {
      const ImVec2 center{
        work_pos.x + work_size.x * 0.5f, work_pos.y + work_size.y * 0.5f
      };

      ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
      ImGui::SetNextWindowBgAlpha(0.82f);

      if (ImGui::Begin("##empty_hint", nullptr, overlay_flags | ImGuiWindowFlags_NoInputs))
      {
        ImGui::TextUnformatted("Drop an .obj model here");
        ImGui::TextDisabled("or use File > Open Model (Ctrl+O)");
        ImGui::Spacing();
        ImGui::TextDisabled("You can also drop a PNG/JPG/BMP/TGA image to use");
        ImGui::TextDisabled("as the selected material's color texture.");
      }

      ImGui::End();
    }

    if (!toast_message.empty() && (toast_timer > 0.0f))
    {
      const Fl32 alpha{ std::min(1.0f, toast_timer / 0.45f) };
      const Fl32 shade{ toast_error ? 1.0f : 0.78f };
      const ImVec4 text_color{ shade, shade, shade, alpha };
      const ImVec2 toast_pos{
        work_pos.x + work_size.x * 0.5f, work_pos.y + work_size.y - 52.0f
      };

      ImGui::SetNextWindowPos(toast_pos, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
      ImGui::SetNextWindowBgAlpha(0.92f * alpha);

      if (ImGui::Begin("##toast", nullptr, overlay_flags | ImGuiWindowFlags_NoInputs))
      {
        ImGui::PushStyleColor(ImGuiCol_Text, text_color);
        ImGui::TextUnformatted(toast_message.c_str());
        ImGui::PopStyleColor();
      }

      ImGui::End();
    }

    const Char* const hint{
      "Left drag: orbit   |   Right drag: pan   |   Wheel: zoom   |   F: focus"
    };
    const ImVec2 hint_size{ ImGui::CalcTextSize(hint) };

    ImGui::SetNextWindowPos(
      ImVec2(
        work_pos.x + work_size.x - 16.0f,
        work_pos.y + work_size.y - 14.0f
      ),
      ImGuiCond_Always, ImVec2(1.0f, 1.0f)
    );
    ImGui::SetNextWindowBgAlpha(0.0f);

    if (ImGui::Begin(
      "##controls_hint", nullptr,
      overlay_flags | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBackground
    ))
    {
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.74f, 0.74f, 0.74f, 0.60f));
      ImGui::TextUnformatted(hint);
      ImGui::PopStyleColor();
      (void)hint_size;
    }

    ImGui::End();
  }

  Void DrawUi(Fl32 delta_time)
  {
    ImGuiIO& io{ ImGui::GetIO() };

    if (!io.WantTextInput)
    {
      if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_O))
      {
        OpenModelDialog();
      }

      if (ImGui::IsKeyChordPressed(ImGuiKey_F))
      {
        FocusCamera();
      }
    }

    if (toast_timer > 0.0f)
    {
      toast_timer = std::max(0.0f, toast_timer - delta_time);
    }

    DrawMenuBar();
    DrawPanel();
    DrawOverlays();
    DrawAbout();

    if (show_demo)
    {
      ImGui::ShowDemoWindow(&show_demo);
    }
  }

  // -------------------------------------------------------------------------
  // Main loop
  // -------------------------------------------------------------------------

  Bool Run(int argc, char** argv)
  {
    #if defined(VW_DEBUG)
    enable_validation = true;
    #endif

    exe_dir = GetExecutableDirectory();

    {
      // Test hook: render a fixed number of frames and exit (used for smoke tests).
      const Char* smoke_env{ std::getenv("VW_SMOKE_FRAMES") };

      if (smoke_env != nullptr)
      {
        smoke_limit = std::atoi(smoke_env);
      }
    }

    if (!window.Create("3D Viewer", 1600, 900))
    {
      VW_ERROR("Failed to create the application window.");

      return false;
    }

    if (!renderer.Init(window.Handle(), enable_validation))
    {
      window.Destroy();

      return false;
    }

    if (!InitImGui())
    {
      VW_ERROR("Failed to initialize ImGui.");

      ShutdownImGui();
      renderer.Shutdown();
      window.Destroy();

      return false;
    }

    window.OnDrop = [this](const Darr<Strn>& paths) -> Void{
      HandleDrop(paths);
    };

    if (argc > 1)
    {
      LoadModelFile(Fstp{ argv[1] });
    }

    last_time = static_cast<Fl32>(glfwGetTime());

    while (!window.ShouldClose())
    {
      window.PollEvents();

      if (window.IsMinimized())
      {
        window.WaitEvents();

        continue;
      }

      const Fl32 now{ static_cast<Fl32>(glfwGetTime()) };
      const Fl32 delta_time{ std::clamp(now - last_time, 0.0f, 0.1f) };

      last_time = now;
      elapsed_time += delta_time;

      UpdateFps(delta_time);

      ImGui_ImplVulkan_NewFrame();
      ImGui_ImplGlfw_NewFrame();
      ImGui::NewFrame();

      HandleCameraInput();
      DrawUi(delta_time);

      ImGui::Render();

      if (!renderer.BeginFrame(settings))
      {
        if (window.IsMinimized())
        {
          window.WaitEvents();
        }

        continue;
      }

      if (renderer.WasSwapchainRecreated())
      {
        ImGui_ImplVulkan_SetMinImageCount(renderer.GetSwapchainImageCount());
      }

      Ui32 framebuffer_width{ 0 };
      Ui32 framebuffer_height{ 0 };

      window.FramebufferSize(framebuffer_width, framebuffer_height);

      scene.view = camera.ViewMatrix();
      scene.aspect = (framebuffer_height > 0) ?
      (static_cast<Fl32>(framebuffer_width) / static_cast<Fl32>(framebuffer_height)) :
      1.0f;
      scene.projection = camera.ProjectionMatrix(scene.aspect);
      scene.camera_position = camera.Position();
      scene.time = elapsed_time;

      renderer.DrawScene(scene, settings);
      renderer.RenderImGui(ImGui::GetDrawData());
      renderer.EndFrame();

      rendered_frames++;

      if ((smoke_limit > 0) && (rendered_frames >= smoke_limit))
      {
        window.RequestClose();
      }
    }

    if (renderer.IsInitialized())
    {
      vkDeviceWaitIdle(static_cast<VkDevice>(renderer.GetVulkanDevice()));
    }

    ShutdownImGui();
    renderer.Shutdown();
    window.Destroy();

    return true;
  }
};

}

int main(int argc, char** argv)
{
  APP::App app{ };

  return app.Run(argc, argv) ? 0 : 1;
}
