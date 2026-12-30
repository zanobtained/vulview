#include "VW/Renderer.hpp"

#include "VW/Model.hpp"

#include <volk.h>

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_vulkan.h>

#include <stb_image.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <limits>

namespace VW
{

namespace
{

constexpr Ui32 MAX_FRAMES{ 2 };
constexpr VkFormat DEPTH_FORMAT_CANDIDATES[]{
  VK_FORMAT_D32_SFLOAT,
  VK_FORMAT_D24_UNORM_S8_UINT,
  VK_FORMAT_D16_UNORM
};

struct SceneUniforms
{
  glm::mat4 view_proj{ 1.0f };
  glm::mat4 inv_view_proj{ 1.0f };
  glm::vec4 camera_pos{ 0.0f };
  glm::vec4 light_dir{ 0.0f, 1.0f, 0.0f, 0.0f };
  glm::vec4 light_color{ 1.0f };
  glm::vec4 ambient_color{ 0.3f, 0.3f, 0.3f, 0.0f };
  glm::vec4 grid_plane{ 0.0f }; // xyz = plane center, w = cell size
  glm::vec4 grid_fade{ 1.0f, 10.0f, 1.0f, 0.0f }; // fade start, fade end, opacity
};

static_assert(sizeof(SceneUniforms) == 224, "SceneUniforms std140 mismatch");

struct PushConstants
{
  glm::mat4 model{ 1.0f };
  glm::vec4 base_color{ 1.0f };
  glm::vec4 emissive{ 0.0f, 0.0f, 0.0f, 1.0f };
  glm::vec4 params{ 0.0f, 0.5f, 1.0f, 0.0f }; // metallic, roughness, normal scale, flags
};

static_assert(sizeof(PushConstants) == 112, "PushConstants layout mismatch");

struct GpuBuffer
{
  VkBuffer buffer{ VK_NULL_HANDLE };
  VkDeviceMemory memory{ VK_NULL_HANDLE };
  VkDeviceSize size{ 0 };
};

struct GpuTexture
{
  VkImage image{ VK_NULL_HANDLE };
  VkDeviceMemory memory{ VK_NULL_HANDLE };
  VkImageView view{ VK_NULL_HANDLE };
  VkSampler sampler{ VK_NULL_HANDLE };
  Ui32 width{ 0 };
  Ui32 height{ 0 };
  Ui32 mip_levels{ 1 };

  Bool IsValid() const
  {
    return image != VK_NULL_HANDLE;
  }
};

struct GpuMaterial
{
  MaterialParams params{ };
  GpuTexture base_texture{ };
  GpuTexture normal_texture{ };
  Fstp base_path{ };
  Fstp normal_path{ };
};

struct FrameData
{
  VkCommandBuffer command_buffer{ VK_NULL_HANDLE };
  VkFence fence{ VK_NULL_HANDLE };
  VkSemaphore image_available{ VK_NULL_HANDLE };
  GpuBuffer uniform_buffer{ };
  Void* uniform_mapped{ nullptr };
  VkDescriptorSet descriptor_set{ VK_NULL_HANDLE };
};

Bool ReadBinaryFile(const Fstp& path, Darr<Ui32>& words)
{
  std::ifstream file{ path, std::ios::binary | std::ios::ate };

  if (!file.is_open())
  {
    return false;
  }

  const std::streamsize size{ file.tellg() };

  if ((size <= 0) || ((size % 4) != 0))
  {
    return false;
  }

  file.seekg(0);
  words.resize(static_cast<size_t>(size) / 4);
  file.read(reinterpret_cast<Char*>(words.data()), size);

  return static_cast<Bool>(file);
}

Strn NarrowPath(const Fstp& path)
{
  const std::u8string text{ path.u8string() };

  return Strn(reinterpret_cast<const Char*>(text.data()), text.size());
}

}

struct Renderer::Impl
{
  GLFWwindow* window{ nullptr };
  Bool initialized{ false };

  VkInstance instance{ VK_NULL_HANDLE };
  VkDebugUtilsMessengerEXT debug_messenger{ VK_NULL_HANDLE };
  VkSurfaceKHR surface{ VK_NULL_HANDLE };
  VkPhysicalDevice physical_device{ VK_NULL_HANDLE };
  VkDevice device{ VK_NULL_HANDLE };
  VkQueue queue{ VK_NULL_HANDLE };
  Ui32 queue_family{ 0 };
  VkCommandPool command_pool{ VK_NULL_HANDLE };

  RendererInfo info{ };
  Bool validation_enabled{ false };
  Bool wireframe_supported{ false };

  // Swapchain
  VkSwapchainKHR swapchain{ VK_NULL_HANDLE };
  VkFormat swapchain_format{ VK_FORMAT_UNDEFINED };
  VkExtent2D swapchain_extent{ 0, 0 };
  Darr<VkImage> swapchain_images{ };
  Darr<VkImageView> swapchain_views{ };
  Darr<VkImage> depth_images{ };
  Darr<VkDeviceMemory> depth_memories{ };
  Darr<VkImageView> depth_views{ };
  Darr<VkSemaphore> render_finished{ };
  VkFormat depth_format{ VK_FORMAT_UNDEFINED };
  VkImageAspectFlags depth_aspect{ VK_IMAGE_ASPECT_DEPTH_BIT };
  Bool pending_recreate{ false };
  Bool swapchain_recreated{ false };

  // Rendering objects
  VkDescriptorSetLayout descriptor_set_layout{ VK_NULL_HANDLE };
  VkPipelineLayout pipeline_layout{ VK_NULL_HANDLE };
  VkDescriptorPool descriptor_pool{ VK_NULL_HANDLE };
  VkPipeline mesh_pipelines[2][3]{ };
  VkPipeline grid_pipeline{ VK_NULL_HANDLE };
  VkFormat pipeline_color_format{ VK_FORMAT_UNDEFINED };
  VkFormat pipeline_depth_format{ VK_FORMAT_UNDEFINED };

  VkDescriptorPool material_pool{ VK_NULL_HANDLE };
  Darr<VkDescriptorSet> material_sets{ }; // [frame * material_count + material]

  FrameData frames[MAX_FRAMES]{ };
  Ui32 frame_index{ 0 };
  Ui32 image_index{ 0 };

  // Scene resources
  Darr<GpuBuffer> vertex_buffers{ }; // one per submesh? single shared buffer + one index buffer
  GpuBuffer vertex_buffer{ };
  GpuBuffer index_buffer{ };
  struct GpuSubmesh
  {
    Ui32 first_index{ 0 };
    Ui32 index_count{ 0 };
    Ui32 material{ 0 };
  };
  Darr<GpuSubmesh> submeshes{ };
  Darr<GpuMaterial> materials{ };
  Bool has_model{ false };
  glm::vec3 bounds_min{ 0.0f };
  glm::vec3 bounds_max{ 0.0f };
  Ui32 vertex_count{ 0 };
  Ui32 triangle_count{ 0 };
  Strn model_name{ };

  GpuTexture default_white{ };
  GpuTexture default_normal{ };

  Bool frame_active{ false };
  VkCommandBuffer active_command{ VK_NULL_HANDLE };

  // ---------------------------------------------------------------------
  // Small utilities
  // ---------------------------------------------------------------------

  Bool Check(VkResult result, Strv what)
  {
    if (result != VK_SUCCESS)
    {
      VW_ERROR("{} failed (VkResult {}).", what, static_cast<int>(result));

      return false;
    }

    return true;
  }

  Ui32 FindMemoryType(Ui32 type_bits, VkMemoryPropertyFlags properties)
  {
    VkPhysicalDeviceMemoryProperties memory_properties{ };

    vkGetPhysicalDeviceMemoryProperties(physical_device, &memory_properties);

    for (Ui32 i = 0; i < memory_properties.memoryTypeCount; i++)
    {
      if (
        ((type_bits & (1u << i)) != 0) &&
        (
          (memory_properties.memoryTypes[i].propertyFlags & properties) ==
          properties
        )
      )
      {
        return i;
      }
    }

    return std::numeric_limits<Ui32>::max();
  }

  Bool CreateBuffer(
    VkDeviceSize size, VkBufferUsageFlags usage,
    VkMemoryPropertyFlags properties, GpuBuffer& out
  )
  {
    VkBufferCreateInfo buffer_info{ };

    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer_info.size = size;
    buffer_info.usage = usage;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (!Check(vkCreateBuffer(device, &buffer_info, nullptr, &out.buffer), "vkCreateBuffer"))
    {
      return false;
    }

    VkMemoryRequirements requirements{ };

    vkGetBufferMemoryRequirements(device, out.buffer, &requirements);

    VkMemoryAllocateInfo alloc_info{ };

    alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc_info.allocationSize = requirements.size;
    alloc_info.memoryTypeIndex = FindMemoryType(requirements.memoryTypeBits, properties);

    if (
      (alloc_info.memoryTypeIndex == std::numeric_limits<Ui32>::max()) ||
      (!Check(vkAllocateMemory(device, &alloc_info, nullptr, &out.memory), "vkAllocateMemory"))
    )
    {
      DestroyBuffer(out);

      return false;
    }

    if (!Check(vkBindBufferMemory(device, out.buffer, out.memory, 0), "vkBindBufferMemory"))
    {
      DestroyBuffer(out);

      return false;
    }

    out.size = size;

    return true;
  }

  Void DestroyBuffer(GpuBuffer& buffer)
  {
    if (buffer.buffer != VK_NULL_HANDLE)
    {
      vkDestroyBuffer(device, buffer.buffer, nullptr);
    }

    if (buffer.memory != VK_NULL_HANDLE)
    {
      vkFreeMemory(device, buffer.memory, nullptr);
    }

    buffer = GpuBuffer{ };
  }

  VkCommandBuffer BeginSingleTime()
  {
    VkCommandBufferAllocateInfo alloc_info{ };

    alloc_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc_info.commandPool = command_pool;
    alloc_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc_info.commandBufferCount = 1;

    VkCommandBuffer command_buffer{ VK_NULL_HANDLE };

    if (!Check(vkAllocateCommandBuffers(device, &alloc_info, &command_buffer), "vkAllocateCommandBuffers"))
    {
      return VK_NULL_HANDLE;
    }

    VkCommandBufferBeginInfo begin_info{ };

    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    if (!Check(vkBeginCommandBuffer(command_buffer, &begin_info), "vkBeginCommandBuffer"))
    {
      vkFreeCommandBuffers(device, command_pool, 1, &command_buffer);

      return VK_NULL_HANDLE;
    }

    return command_buffer;
  }

  Void EndSingleTime(VkCommandBuffer command_buffer)
  {
    if (command_buffer == VK_NULL_HANDLE)
    {
      return;
    }

    if (!Check(vkEndCommandBuffer(command_buffer), "vkEndCommandBuffer"))
    {
      vkFreeCommandBuffers(device, command_pool, 1, &command_buffer);

      return;
    }

    VkSubmitInfo submit_info{ };

    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &command_buffer;

    VkFence fence{ VK_NULL_HANDLE };
    VkFenceCreateInfo fence_info{ };

    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;

    if (!Check(vkCreateFence(device, &fence_info, nullptr, &fence), "vkCreateFence"))
    {
      vkFreeCommandBuffers(device, command_pool, 1, &command_buffer);

      return;
    }

    if (Check(vkQueueSubmit(queue, 1, &submit_info, fence), "vkQueueSubmit"))
    {
      vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX);
    }

    vkDestroyFence(device, fence, nullptr);
    vkFreeCommandBuffers(device, command_pool, 1, &command_buffer);
  }

  Void TransitionImage(
    VkCommandBuffer command_buffer, VkImage image, VkImageAspectFlags aspect,
    VkImageLayout old_layout, VkImageLayout new_layout,
    VkPipelineStageFlags2 source_stage, VkAccessFlags2 source_access,
    VkPipelineStageFlags2 destination_stage, VkAccessFlags2 destination_access,
    Ui32 base_mip = 0, Ui32 mip_count = 1
  )
  {
    VkImageMemoryBarrier2 barrier{ };

    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    barrier.srcStageMask = source_stage;
    barrier.srcAccessMask = source_access;
    barrier.dstStageMask = destination_stage;
    barrier.dstAccessMask = destination_access;
    barrier.oldLayout = old_layout;
    barrier.newLayout = new_layout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = aspect;
    barrier.subresourceRange.baseMipLevel = base_mip;
    barrier.subresourceRange.levelCount = mip_count;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = 1;

    VkDependencyInfo dependency{ };

    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;

    vkCmdPipelineBarrier2(command_buffer, &dependency);
  }

  Bool CreateStagingBuffer(const void* data, VkDeviceSize size, GpuBuffer& out)
  {
    if (!CreateBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, out))
    {
      return false;
    }

    void* mapped{ nullptr };

    if (!Check(vkMapMemory(device, out.memory, 0, size, 0, &mapped), "vkMapMemory"))
    {
      DestroyBuffer(out);

      return false;
    }

    std::memcpy(mapped, data, static_cast<size_t>(size));
    vkUnmapMemory(device, out.memory);

    return true;
  }

  Bool UploadBuffer(
    const void* data, VkDeviceSize size, VkBufferUsageFlags usage,
    VkMemoryPropertyFlags properties, GpuBuffer& out, Strv debug_name
  )
  {
    GpuBuffer staging{ };

    if (!CreateStagingBuffer(data, size, staging))
    {
      VW_ERROR("Failed to create staging buffer for {}.", debug_name);

      return false;
    }

    if (!CreateBuffer(size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, properties, out))
    {
      DestroyBuffer(staging);
      VW_ERROR("Failed to create buffer for {}.", debug_name);

      return false;
    }

    VkCommandBuffer command_buffer{ BeginSingleTime() };

    if (command_buffer == VK_NULL_HANDLE)
    {
      DestroyBuffer(staging);
      DestroyBuffer(out);

      return false;
    }

    VkBufferCopy copy_region{ };

    copy_region.size = size;
    vkCmdCopyBuffer(command_buffer, staging.buffer, out.buffer, 1, &copy_region);
    EndSingleTime(command_buffer);
    DestroyBuffer(staging);

    return true;
  }

  Void DestroyTexture(GpuTexture& texture)
  {
    if (texture.sampler != VK_NULL_HANDLE)
    {
      vkDestroySampler(device, texture.sampler, nullptr);
    }

    if (texture.view != VK_NULL_HANDLE)
    {
      vkDestroyImageView(device, texture.view, nullptr);
    }

    if (texture.image != VK_NULL_HANDLE)
    {
      vkDestroyImage(device, texture.image, nullptr);
    }

    if (texture.memory != VK_NULL_HANDLE)
    {
      vkFreeMemory(device, texture.memory, nullptr);
    }

    texture = GpuTexture{ };
  }

  Bool CreateTextureFromRGBA(
    Ui32 width, Ui32 height, const void* pixels, Bool generate_mips,
    GpuTexture& out, Strv debug_name
  )
  {
    Ui32 mip_levels{ 1 };

    if (generate_mips)
    {
      Ui32 dimension{ std::max(width, height) };

      while (dimension > 1)
      {
        dimension >>= 1;
        mip_levels++;
      }
    }

    VkImageCreateInfo image_info{ };

    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    image_info.extent = { width, height, 1 };
    image_info.mipLevels = mip_levels;
    image_info.arrayLayers = 1;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    if (!Check(vkCreateImage(device, &image_info, nullptr, &out.image), "vkCreateImage"))
    {
      return false;
    }

    VkMemoryRequirements requirements{ };

    vkGetImageMemoryRequirements(device, out.image, &requirements);

    VkMemoryAllocateInfo alloc_info{ };

    alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc_info.allocationSize = requirements.size;
    alloc_info.memoryTypeIndex = FindMemoryType(
      requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
    );

    if (
      (alloc_info.memoryTypeIndex == std::numeric_limits<Ui32>::max()) ||
      (!Check(vkAllocateMemory(device, &alloc_info, nullptr, &out.memory), "vkAllocateMemory")) ||
      (!Check(vkBindImageMemory(device, out.image, out.memory, 0), "vkBindImageMemory"))
    )
    {
      DestroyTexture(out);

      return false;
    }

    const VkDeviceSize pixel_size{ static_cast<VkDeviceSize>(width) * height * 4 };
    GpuBuffer staging{ };

    if (!CreateStagingBuffer(pixels, pixel_size, staging))
    {
      DestroyTexture(out);

      return false;
    }

    VkCommandBuffer command_buffer{ BeginSingleTime() };

    if (command_buffer == VK_NULL_HANDLE)
    {
      DestroyBuffer(staging);
      DestroyTexture(out);

      return false;
    }

    TransitionImage(
      command_buffer, out.image, VK_IMAGE_ASPECT_COLOR_BIT,
      VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
      VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0,
      VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
      0, mip_levels
    );

    VkBufferImageCopy copy_region{ };

    copy_region.bufferOffset = 0;
    copy_region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy_region.imageSubresource.mipLevel = 0;
    copy_region.imageSubresource.baseArrayLayer = 0;
    copy_region.imageSubresource.layerCount = 1;
    copy_region.imageExtent = { width, height, 1 };
    vkCmdCopyBufferToImage(
      command_buffer, staging.buffer, out.image,
      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy_region
    );

    if (mip_levels == 1)
    {
      TransitionImage(
        command_buffer, out.image, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        VK_ACCESS_2_SHADER_READ_BIT
      );
    }
    else
    {
      for (Ui32 level = 1; level < mip_levels; level++)
      {
        const VkPipelineStageFlags2 source_stage{
          (level == 1) ?
          VK_PIPELINE_STAGE_2_COPY_BIT :
          VK_PIPELINE_STAGE_2_BLIT_BIT
        };

        TransitionImage(
          command_buffer, out.image, VK_IMAGE_ASPECT_COLOR_BIT,
          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
          VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
          source_stage, VK_ACCESS_2_TRANSFER_WRITE_BIT,
          VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
          level - 1, 1
        );

        VkImageBlit blit{ };

        blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.srcSubresource.mipLevel = level - 1;
        blit.srcSubresource.baseArrayLayer = 0;
        blit.srcSubresource.layerCount = 1;
        blit.srcOffsets[1] = {
          static_cast<int32_t>(std::max(1u, width >> (level - 1))),
          static_cast<int32_t>(std::max(1u, height >> (level - 1))),
          1
        };
        blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.dstSubresource.mipLevel = level;
        blit.dstSubresource.baseArrayLayer = 0;
        blit.dstSubresource.layerCount = 1;
        blit.dstOffsets[1] = {
          static_cast<int32_t>(std::max(1u, width >> level)),
          static_cast<int32_t>(std::max(1u, height >> level)),
          1
        };

        vkCmdBlitImage(
          command_buffer, out.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
          out.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
          VK_FILTER_LINEAR
        );
      }

      TransitionImage(
        command_buffer, out.image, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_BLIT_BIT, 0,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        VK_ACCESS_2_SHADER_READ_BIT, 0, mip_levels - 1
      );

      TransitionImage(
        command_buffer, out.image, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        VK_ACCESS_2_SHADER_READ_BIT, mip_levels - 1, 1
      );
    }

    EndSingleTime(command_buffer);
    DestroyBuffer(staging);

    VkImageViewCreateInfo view_info{ };

    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = out.image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    view_info.subresourceRange.baseMipLevel = 0;
    view_info.subresourceRange.levelCount = mip_levels;
    view_info.subresourceRange.baseArrayLayer = 0;
    view_info.subresourceRange.layerCount = 1;

    if (!Check(vkCreateImageView(device, &view_info, nullptr, &out.view), "vkCreateImageView"))
    {
      DestroyTexture(out);

      return false;
    }

    VkSamplerCreateInfo sampler_info{ };

    sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler_info.magFilter = VK_FILTER_LINEAR;
    sampler_info.minFilter = VK_FILTER_LINEAR;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler_info.minLod = 0.0f;
    sampler_info.maxLod = static_cast<Fl32>(mip_levels);
    sampler_info.maxAnisotropy = 1.0f;

    if (!Check(vkCreateSampler(device, &sampler_info, nullptr, &out.sampler), "vkCreateSampler"))
    {
      DestroyTexture(out);

      return false;
    }

    out.width = width;
    out.height = height;
    out.mip_levels = mip_levels;

    (void)debug_name;

    return true;
  }

  Bool LoadTextureFromFile(const Fstp& path, GpuTexture& out, Strn& error)
  {
    const Strn narrow{ NarrowPath(path) };
    int width{ 0 };
    int height{ 0 };
    int channels{ 0 };

    stbi_set_flip_vertically_on_load(1);

    stbi_uc* pixels{ stbi_load(narrow.c_str(), &width, &height, &channels, 4) };

    if ((pixels == nullptr) || (width <= 0) || (height <= 0))
    {
      const Char* reason{ stbi_failure_reason() };

      error = std::format(
        "Could not load image '{}' ({}).", path.filename().generic_string(),
        reason != nullptr ? reason : "unknown reason"
      );

      return false;
    }

    const Bool result{ CreateTextureFromRGBA(
      static_cast<Ui32>(width), static_cast<Ui32>(height), pixels, true, out,
      path.filename().generic_string()
    ) };

    stbi_image_free(pixels);

    if (!result)
    {
      error = std::format("Could not upload image '{}'.", path.filename().generic_string());
    }

    return result;
  }

  // ---------------------------------------------------------------------
  // Vulkan setup
  // ---------------------------------------------------------------------

  static VKAPI_ATTR VkBool32 VKAPI_CALL DebugCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT,
    const VkDebugUtilsMessengerCallbackDataEXT* data, Void*
  )
  {
    const Char* text{ (data != nullptr && data->pMessage != nullptr) ? data->pMessage : "(empty)" };

    if (
      severity == VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT
    )
    {
      VW_ERROR("[validation] {}", text);
    }
    else if (severity == VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
    {
      VW_WARN("[validation] {}", text);
    }
    else
    {
      VW_TRACE("[validation] {}", text);
    }

    return VK_FALSE;
  }

  Bool CreateInstance()
  {
    if (volkInitialize() != VK_SUCCESS)
    {
      VW_ERROR("Failed to initialize volk (is a Vulkan loader installed?).");

      return false;
    }

    VkApplicationInfo application_info{ };

    application_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    application_info.pApplicationName = "3D Viewer";
    application_info.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
    application_info.pEngineName = "Viewer";
    application_info.engineVersion = VK_MAKE_VERSION(0, 1, 0);
    application_info.apiVersion = VK_API_VERSION_1_3;

    Ui32 glfw_extension_count{ 0 };
    const Char* const* glfw_extensions{
      glfwGetRequiredInstanceExtensions(&glfw_extension_count)
    };

    Darr<const Char*> extensions{ };
    Darr<const Char*> layers{ };

    for (Ui32 i = 0; i < glfw_extension_count; i++)
    {
      extensions.push_back(glfw_extensions[i]);
    }

    // Available instance extensions.
    Ui32 extension_count{ 0 };

    vkEnumerateInstanceExtensionProperties(nullptr, &extension_count, nullptr);

    Darr<VkExtensionProperties> available_extensions(extension_count);

    vkEnumerateInstanceExtensionProperties(
      nullptr, &extension_count, available_extensions.data()
    );

    auto has_extension{
      [&](const Char* name) -> Bool{
        return std::any_of(
          available_extensions.begin(), available_extensions.end(),
          [&](const VkExtensionProperties& properties) -> Bool{
            return std::strcmp(properties.extensionName, name) == 0;
          }
        );
      }
    };

    constexpr const Char* VALIDATION_LAYER{ "VK_LAYER_KHRONOS_validation" };

    if (validation_enabled)
    {
      // Available instance layers.
      Ui32 layer_count{ 0 };

      vkEnumerateInstanceLayerProperties(&layer_count, nullptr);

      Darr<VkLayerProperties> available_layers(layer_count);

      vkEnumerateInstanceLayerProperties(&layer_count, available_layers.data());

      const Bool layer_found{
        std::any_of(
          available_layers.begin(), available_layers.end(),
          [&](const VkLayerProperties& properties) -> Bool{
            return std::strcmp(properties.layerName, VALIDATION_LAYER) == 0;
          }
        )
      };

      if (layer_found && has_extension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME))
      {
        layers.push_back(VALIDATION_LAYER);
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
      }
      else
      {
        VW_WARN("Validation requested but the layer or debug utils extension is missing.");
        validation_enabled = false;
      }
    }

    VkInstanceCreateInfo create_info{ };

    create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create_info.pApplicationInfo = &application_info;
    create_info.enabledLayerCount = static_cast<Ui32>(layers.size());
    create_info.ppEnabledLayerNames = layers.data();
    create_info.enabledExtensionCount = static_cast<Ui32>(extensions.size());
    create_info.ppEnabledExtensionNames = extensions.data();

    if (!Check(vkCreateInstance(&create_info, nullptr, &instance), "vkCreateInstance"))
    {
      return false;
    }

    volkLoadInstance(instance);

    if (validation_enabled && (vkCreateDebugUtilsMessengerEXT != nullptr))
    {
      VkDebugUtilsMessengerCreateInfoEXT messenger_info{ };

      messenger_info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
      messenger_info.messageSeverity =
      VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
      VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
      messenger_info.messageType =
      VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
      VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
      VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
      messenger_info.pfnUserCallback = &DebugCallback;

      vkCreateDebugUtilsMessengerEXT(instance, &messenger_info, nullptr, &debug_messenger);
    }

    return true;
  }

  Bool PickPhysicalDevice()
  {
    Ui32 device_count{ 0 };

    if (!Check(vkEnumeratePhysicalDevices(instance, &device_count, nullptr), "vkEnumeratePhysicalDevices"))
    {
      return false;
    }

    if (device_count == 0)
    {
      VW_ERROR("No Vulkan capable GPU was found.");

      return false;
    }

    Darr<VkPhysicalDevice> devices(device_count);

    vkEnumeratePhysicalDevices(instance, &device_count, devices.data());

    Ui32 best_score{ 0 };

    for (VkPhysicalDevice candidate : devices)
    {
      VkPhysicalDeviceProperties properties{ };

      vkGetPhysicalDeviceProperties(candidate, &properties);

      if (properties.apiVersion < VK_API_VERSION_1_3)
      {
        continue;
      }

      Ui32 candidate_queue{ std::numeric_limits<Ui32>::max() };
      Ui32 queue_count{ 0 };

      vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queue_count, nullptr);

      Darr<VkQueueFamilyProperties> queue_properties(queue_count);

      vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queue_count, queue_properties.data());

      for (Ui32 i = 0; i < queue_count; i++)
      {
        VkBool32 present_supported{ VK_FALSE };

        vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, surface, &present_supported);

        if (
          ((queue_properties[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) &&
          (present_supported == VK_TRUE)
        )
        {
          candidate_queue = i;

          break;
        }
      }

      if (candidate_queue == std::numeric_limits<Ui32>::max())
      {
        continue;
      }

      Ui32 candidate_extension_count{ 0 };

      vkEnumerateDeviceExtensionProperties(candidate, nullptr, &candidate_extension_count, nullptr);

      Darr<VkExtensionProperties> candidate_extensions(candidate_extension_count);

      vkEnumerateDeviceExtensionProperties(
        candidate, nullptr, &candidate_extension_count, candidate_extensions.data()
      );

      const Bool swapchain_supported{
        std::any_of(
          candidate_extensions.begin(), candidate_extensions.end(),
          [](const VkExtensionProperties& entry) -> Bool{
            return std::strcmp(entry.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
          }
        )
      };

      if (!swapchain_supported)
      {
        continue;
      }

      VkPhysicalDeviceVulkan13Features features13{ };

      features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;

      VkPhysicalDeviceFeatures2 features{ };

      features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
      features.pNext = &features13;

      vkGetPhysicalDeviceFeatures2(candidate, &features);

      if ((!features13.dynamicRendering) || (!features13.synchronization2))
      {
        continue;
      }

      Ui32 score{ 0 };

      switch (properties.deviceType)
      {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: score = 1000; break;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: score = 500; break;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: score = 300; break;
        case VK_PHYSICAL_DEVICE_TYPE_CPU: score = 100; break;
        default: score = 10; break;
      }

      if (score > best_score)
      {
        best_score = score;
        physical_device = candidate;
        queue_family = candidate_queue;
        info.gpu_name = properties.deviceName;
        info.api_version = properties.apiVersion;
      }
    }

    if (physical_device == VK_NULL_HANDLE)
    {
      VW_ERROR("No GPU satisfies Vulkan 1.3 dynamic rendering and synchronization2 requirements.");

      return false;
    }

    VkPhysicalDeviceFeatures supported_features{ };

    vkGetPhysicalDeviceFeatures(physical_device, &supported_features);

    wireframe_supported = (supported_features.fillModeNonSolid == VK_TRUE);

    return true;
  }

  Bool CreateDevice()
  {
    VkPhysicalDeviceVulkan13Features features13{ };

    features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    features13.dynamicRendering = VK_TRUE;
    features13.synchronization2 = VK_TRUE;

    VkPhysicalDeviceFeatures2 features{ };

    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features.pNext = &features13;
    features.features.fillModeNonSolid = wireframe_supported ? VK_TRUE : VK_FALSE;

    const Fl32 priority{ 1.0f };

    VkDeviceQueueCreateInfo queue_create_info{ };

    queue_create_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue_create_info.queueFamilyIndex = queue_family;
    queue_create_info.queueCount = 1;
    queue_create_info.pQueuePriorities = &priority;

    const Char* const device_extensions[]{ VK_KHR_SWAPCHAIN_EXTENSION_NAME };

    VkDeviceCreateInfo create_info{ };

    create_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    create_info.pNext = &features;
    create_info.queueCreateInfoCount = 1;
    create_info.pQueueCreateInfos = &queue_create_info;
    create_info.enabledExtensionCount = 1;
    create_info.ppEnabledExtensionNames = device_extensions;

    if (!Check(vkCreateDevice(physical_device, &create_info, nullptr, &device), "vkCreateDevice"))
    {
      return false;
    }

    volkLoadDevice(device);
    vkGetDeviceQueue(device, queue_family, 0, &queue);

    VkCommandPoolCreateInfo pool_info{ };

    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool_info.queueFamilyIndex = queue_family;

    if (!Check(vkCreateCommandPool(device, &pool_info, nullptr, &command_pool), "vkCreateCommandPool"))
    {
      return false;
    }

    return true;
  }

  // ---------------------------------------------------------------------
  // Swapchain
  // ---------------------------------------------------------------------

  Void DestroySwapchainResources()
  {
    for (VkSemaphore semaphore : render_finished)
    {
      if (semaphore != VK_NULL_HANDLE)
      {
        vkDestroySemaphore(device, semaphore, nullptr);
      }
    }

    render_finished.clear();

    for (VkImageView view : swapchain_views)
    {
      if (view != VK_NULL_HANDLE)
      {
        vkDestroyImageView(device, view, nullptr);
      }
    }

    swapchain_views.clear();

    for (VkImageView view : depth_views)
    {
      if (view != VK_NULL_HANDLE)
      {
        vkDestroyImageView(device, view, nullptr);
      }
    }

    depth_views.clear();

    for (Ui32 i = 0; i < depth_images.size(); i++)
    {
      if (depth_images[i] != VK_NULL_HANDLE)
      {
        vkDestroyImage(device, depth_images[i], nullptr);
      }

      if ((i < depth_memories.size()) && (depth_memories[i] != VK_NULL_HANDLE))
      {
        vkFreeMemory(device, depth_memories[i], nullptr);
      }
    }

    depth_images.clear();
    depth_memories.clear();
    swapchain_images.clear();

    if (swapchain != VK_NULL_HANDLE)
    {
      vkDestroySwapchainKHR(device, swapchain, nullptr);
      swapchain = VK_NULL_HANDLE;
    }
  }

  Bool CreateSwapchainObjects(Ui32 preferred_width, Ui32 preferred_height)
  {
    VkSurfaceCapabilitiesKHR capabilities{ };

    if (!Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_device, surface, &capabilities), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR"))
    {
      return false;
    }

    Ui32 format_count{ 0 };

    vkGetPhysicalDeviceSurfaceFormatsKHR(physical_device, surface, &format_count, nullptr);

    if (format_count == 0)
    {
      VW_ERROR("The surface reports no supported formats.");

      return false;
    }

    Darr<VkSurfaceFormatKHR> formats(format_count);

    vkGetPhysicalDeviceSurfaceFormatsKHR(physical_device, surface, &format_count, formats.data());

    // A UNORM target is preferred on purpose: ImGui colors are already in sRGB
    // and the mesh shader gamma-encodes manually, so an sRGB attachment would
    // apply the transfer function twice.
    const VkFormat preferred_formats[]{
      VK_FORMAT_B8G8R8A8_UNORM,
      VK_FORMAT_R8G8B8A8_UNORM,
      VK_FORMAT_A2B10G10R10_UNORM_PACK32
    };

    VkSurfaceFormatKHR chosen_format{ formats[0] };
    Bool format_found{ false };

    for (VkFormat preferred : preferred_formats)
    {
      for (const VkSurfaceFormatKHR& candidate : formats)
      {
        if ((candidate.format == preferred) && (candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR))
        {
          chosen_format = candidate;
          format_found = true;

          break;
        }
      }

      if (format_found)
      {
        break;
      }
    }

    if (!format_found)
    {
      for (const VkSurfaceFormatKHR& candidate : formats)
      {
        if (candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
        {
          chosen_format = candidate;
          format_found = true;

          break;
        }
      }
    }

    Ui32 present_mode_count{ 0 };

    vkGetPhysicalDeviceSurfacePresentModesKHR(physical_device, surface, &present_mode_count, nullptr);

    Darr<VkPresentModeKHR> present_modes(present_mode_count);

    vkGetPhysicalDeviceSurfacePresentModesKHR(physical_device, surface, &present_mode_count, present_modes.data());

    VkPresentModeKHR chosen_present_mode{ VK_PRESENT_MODE_FIFO_KHR };

    if (std::find(present_modes.begin(), present_modes.end(), VK_PRESENT_MODE_MAILBOX_KHR) != present_modes.end())
    {
      chosen_present_mode = VK_PRESENT_MODE_MAILBOX_KHR;
    }

    VkExtent2D extent{ capabilities.currentExtent };

    if (
      (capabilities.currentExtent.width == 0xFFFFFFFFu) ||
      (capabilities.currentExtent.height == 0xFFFFFFFFu)
    )
    {
      extent.width = std::clamp(
        preferred_width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width
      );
      extent.height = std::clamp(
        preferred_height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height
      );
    }

    Ui32 image_count{ capabilities.minImageCount + 1 };

    if ((capabilities.maxImageCount > 0) && (image_count > capabilities.maxImageCount))
    {
      image_count = capabilities.maxImageCount;
    }

    VkCompositeAlphaFlagBitsKHR composite_alpha{ VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR };

    if ((capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) == 0)
    {
      const VkCompositeAlphaFlagBitsKHR candidates[]{
        VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR
      };

      for (VkCompositeAlphaFlagBitsKHR candidate : candidates)
      {
        if ((capabilities.supportedCompositeAlpha & candidate) != 0)
        {
          composite_alpha = candidate;

          break;
        }
      }
    }

    VkSwapchainCreateInfoKHR create_info{ };

    create_info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    create_info.surface = surface;
    create_info.minImageCount = image_count;
    create_info.imageFormat = chosen_format.format;
    create_info.imageColorSpace = chosen_format.colorSpace;
    create_info.imageExtent = extent;
    create_info.imageArrayLayers = 1;
    create_info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    create_info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    create_info.preTransform = capabilities.currentTransform;
    create_info.compositeAlpha = composite_alpha;
    create_info.presentMode = chosen_present_mode;
    create_info.clipped = VK_TRUE;
    create_info.oldSwapchain = VK_NULL_HANDLE;

    if (!Check(vkCreateSwapchainKHR(device, &create_info, nullptr, &swapchain), "vkCreateSwapchainKHR"))
    {
      return false;
    }

    Ui32 swapchain_image_count{ 0 };

    vkGetSwapchainImagesKHR(device, swapchain, &swapchain_image_count, nullptr);
    swapchain_images.resize(swapchain_image_count);
    vkGetSwapchainImagesKHR(device, swapchain, &swapchain_image_count, swapchain_images.data());

    swapchain_format = chosen_format.format;
    swapchain_extent = extent;

    for (Ui32 i = 0; i < swapchain_image_count; i++)
    {
      VkImageViewCreateInfo view_info{ };

      view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
      view_info.image = swapchain_images[i];
      view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
      view_info.format = swapchain_format;
      view_info.components = {
        VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
        VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY
      };
      view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      view_info.subresourceRange.levelCount = 1;
      view_info.subresourceRange.layerCount = 1;

      VkImageView view{ VK_NULL_HANDLE };

      if (!Check(vkCreateImageView(device, &view_info, nullptr, &view), "vkCreateImageView (swapchain)"))
      {
        DestroySwapchainResources();

        return false;
      }

      swapchain_views.push_back(view);
    }

    // Depth format selection.
    VkFormat selected_depth{ VK_FORMAT_UNDEFINED };

    for (VkFormat candidate : DEPTH_FORMAT_CANDIDATES)
    {
      VkFormatProperties properties{ };

      vkGetPhysicalDeviceFormatProperties(physical_device, candidate, &properties);

      if ((properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0)
      {
        selected_depth = candidate;

        break;
      }
    }

    if (selected_depth == VK_FORMAT_UNDEFINED)
    {
      VW_ERROR("No supported depth format was found.");
      DestroySwapchainResources();

      return false;
    }

    depth_format = selected_depth;
    depth_aspect = (depth_format == VK_FORMAT_D24_UNORM_S8_UINT) ?
    (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT) :
    VK_IMAGE_ASPECT_DEPTH_BIT;

    for (Ui32 i = 0; i < swapchain_image_count; i++)
    {
      VkImageCreateInfo image_info{ };

      image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
      image_info.imageType = VK_IMAGE_TYPE_2D;
      image_info.format = depth_format;
      image_info.extent = { extent.width, extent.height, 1 };
      image_info.mipLevels = 1;
      image_info.arrayLayers = 1;
      image_info.samples = VK_SAMPLE_COUNT_1_BIT;
      image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
      image_info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
      image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
      image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

      VkImage depth_image{ VK_NULL_HANDLE };

      if (!Check(vkCreateImage(device, &image_info, nullptr, &depth_image), "vkCreateImage (depth)"))
      {
        DestroySwapchainResources();

        return false;
      }

      depth_images.push_back(depth_image);

      VkMemoryRequirements requirements{ };

      vkGetImageMemoryRequirements(device, depth_image, &requirements);

      VkMemoryAllocateInfo alloc_info{ };

      alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
      alloc_info.allocationSize = requirements.size;
      alloc_info.memoryTypeIndex = FindMemoryType(
        requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
      );

      VkDeviceMemory depth_memory{ VK_NULL_HANDLE };

      if (
        (alloc_info.memoryTypeIndex == std::numeric_limits<Ui32>::max()) ||
        (!Check(vkAllocateMemory(device, &alloc_info, nullptr, &depth_memory), "vkAllocateMemory (depth)")) ||
        (!Check(vkBindImageMemory(device, depth_image, depth_memory, 0), "vkBindImageMemory (depth)"))
      )
      {
        if (depth_memory != VK_NULL_HANDLE)
        {
          vkFreeMemory(device, depth_memory, nullptr);
        }

        DestroySwapchainResources();

        return false;
      }

      depth_memories.push_back(depth_memory);

      VkImageViewCreateInfo depth_view_info{ };

      depth_view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
      depth_view_info.image = depth_image;
      depth_view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
      depth_view_info.format = depth_format;
      depth_view_info.subresourceRange.aspectMask = depth_aspect;
      depth_view_info.subresourceRange.levelCount = 1;
      depth_view_info.subresourceRange.layerCount = 1;

      VkImageView depth_view{ VK_NULL_HANDLE };

      if (!Check(vkCreateImageView(device, &depth_view_info, nullptr, &depth_view), "vkCreateImageView (depth)"))
      {
        DestroySwapchainResources();

        return false;
      }

      depth_views.push_back(depth_view);

      VkSemaphoreCreateInfo semaphore_info{ };

      semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

      VkSemaphore render_semaphore{ VK_NULL_HANDLE };

      if (!Check(vkCreateSemaphore(device, &semaphore_info, nullptr, &render_semaphore), "vkCreateSemaphore"))
      {
        DestroySwapchainResources();

        return false;
      }

      render_finished.push_back(render_semaphore);
    }

    return true;
  }

  Bool CreateSwapchain()
  {
    int width{ 0 };
    int height{ 0 };

    glfwGetFramebufferSize(window, &width, &height);

    const Ui32 safe_width{ static_cast<Ui32>(std::max(width, 1)) };
    const Ui32 safe_height{ static_cast<Ui32>(std::max(height, 1)) };

    return CreateSwapchainObjects(safe_width, safe_height);
  }

  Bool RecreateSwapchain()
  {
    int width{ 0 };
    int height{ 0 };

    glfwGetFramebufferSize(window, &width, &height);

    if ((width <= 0) || (height <= 0))
    {
      return false;
    }

    if (!Check(vkDeviceWaitIdle(device), "vkDeviceWaitIdle"))
    {
      return false;
    }

    DestroySwapchainResources();

    if (!CreateSwapchainObjects(static_cast<Ui32>(width), static_cast<Ui32>(height)))
    {
      pending_recreate = true;

      return false;
    }

    pending_recreate = false;
    swapchain_recreated = true;

    if ((pipeline_color_format != swapchain_format) || (pipeline_depth_format != depth_format))
    {
      if (!CreatePipelines())
      {
        return false;
      }
    }

    VW_INFO(
      "Swapchain recreated ({}x{}, {} images).",
      swapchain_extent.width, swapchain_extent.height,
      static_cast<Ui32>(swapchain_images.size())
    );

    return true;
  }

  // ---------------------------------------------------------------------
  // Pipeline setup
  // ---------------------------------------------------------------------

  Bool CreateDescriptorLayout()
  {
    VkDescriptorSetLayoutBinding bindings[3]{ };

    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[2].binding = 2;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layout_info{ };

    layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout_info.bindingCount = 3;
    layout_info.pBindings = bindings;

    if (!Check(vkCreateDescriptorSetLayout(device, &layout_info, nullptr, &descriptor_set_layout), "vkCreateDescriptorSetLayout"))
    {
      return false;
    }

    VkPushConstantRange push_range{ };

    push_range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    push_range.offset = 0;
    push_range.size = sizeof(PushConstants);

    VkPipelineLayoutCreateInfo pipeline_info{ };

    pipeline_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipeline_info.setLayoutCount = 1;
    pipeline_info.pSetLayouts = &descriptor_set_layout;
    pipeline_info.pushConstantRangeCount = 1;
    pipeline_info.pPushConstantRanges = &push_range;

    return Check(vkCreatePipelineLayout(device, &pipeline_info, nullptr, &pipeline_layout), "vkCreatePipelineLayout");
  }

  Bool LoadShaderModule(Strv file_name, VkShaderModule& out)
  {
    const Fstp path{ GetExecutableDirectory() / Strn{ file_name } };
    Darr<Ui32> words{ };

    if (!ReadBinaryFile(path, words))
    {
      VW_ERROR("Missing or unreadable shader '{}' (looked in '{}').", file_name, path.generic_string());

      return false;
    }

    VkShaderModuleCreateInfo create_info{ };

    create_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    create_info.codeSize = words.size() * sizeof(Ui32);
    create_info.pCode = words.data();

    if (!Check(vkCreateShaderModule(device, &create_info, nullptr, &out), "vkCreateShaderModule"))
    {
      return false;
    }

    return true;
  }

  VkPipeline CreateGraphicsPipeline(
    VkShaderModule vertex_shader, VkShaderModule fragment_shader,
    Bool use_mesh_input, Bool wireframe, VkCullModeFlags cull_mode, Bool depth_write
  )
  {
    VkPipelineShaderStageCreateInfo stages[2]{ };

    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex_shader;
    stages[0].pName = "main";

    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment_shader;
    stages[1].pName = "main";

    VkVertexInputBindingDescription binding{ };

    binding.binding = 0;
    binding.stride = sizeof(Vertex);
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription attributes[4]{ };

    attributes[0] = {
      0, 0, VK_FORMAT_R32G32B32_SFLOAT,
      static_cast<Ui32>(offsetof(Vertex, position))
    };
    attributes[1] = {
      1, 0, VK_FORMAT_R32G32B32_SFLOAT,
      static_cast<Ui32>(offsetof(Vertex, normal))
    };
    attributes[2] = {
      2, 0, VK_FORMAT_R32G32_SFLOAT,
      static_cast<Ui32>(offsetof(Vertex, uv))
    };
    attributes[3] = {
      3, 0, VK_FORMAT_R32G32B32A32_SFLOAT,
      static_cast<Ui32>(offsetof(Vertex, tangent))
    };

    VkPipelineVertexInputStateCreateInfo vertex_input{ };

    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    if (use_mesh_input)
    {
      vertex_input.vertexBindingDescriptionCount = 1;
      vertex_input.pVertexBindingDescriptions = &binding;
      vertex_input.vertexAttributeDescriptionCount = 4;
      vertex_input.pVertexAttributeDescriptions = attributes;
    }

    VkPipelineInputAssemblyStateCreateInfo input_assembly{ };

    input_assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewport_state{ };

    viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport_state.viewportCount = 1;
    viewport_state.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterization{ };

    rasterization.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterization.polygonMode = (wireframe && wireframe_supported) ?
    VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    rasterization.cullMode = cull_mode;
    // The projection mirrors Y for Vulkan clip space, so counter-clockwise
    // faces in model space are clockwise in framebuffer space.
    rasterization.frontFace = VK_FRONT_FACE_CLOCKWISE;
    rasterization.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo multisample{ };

    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depth_stencil{ };

    depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth_stencil.depthTestEnable = VK_TRUE;
    depth_stencil.depthWriteEnable = depth_write ? VK_TRUE : VK_FALSE;
    depth_stencil.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

    VkPipelineColorBlendAttachmentState blend_attachment{ };

    blend_attachment.blendEnable = VK_TRUE;
    blend_attachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    blend_attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend_attachment.colorBlendOp = VK_BLEND_OP_ADD;
    blend_attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend_attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend_attachment.alphaBlendOp = VK_BLEND_OP_ADD;
    blend_attachment.colorWriteMask =
    VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
    VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    VkPipelineColorBlendStateCreateInfo color_blend{ };

    color_blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    color_blend.attachmentCount = 1;
    color_blend.pAttachments = &blend_attachment;

    const VkDynamicState dynamic_states[]{ VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };

    VkPipelineDynamicStateCreateInfo dynamic_state{ };

    dynamic_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic_state.dynamicStateCount = 2;
    dynamic_state.pDynamicStates = dynamic_states;

    VkPipelineRenderingCreateInfo rendering{ };

    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &swapchain_format;
    rendering.depthAttachmentFormat = depth_format;

    VkGraphicsPipelineCreateInfo pipeline_info{ };

    pipeline_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline_info.pNext = &rendering;
    pipeline_info.stageCount = 2;
    pipeline_info.pStages = stages;
    pipeline_info.pVertexInputState = &vertex_input;
    pipeline_info.pInputAssemblyState = &input_assembly;
    pipeline_info.pViewportState = &viewport_state;
    pipeline_info.pRasterizationState = &rasterization;
    pipeline_info.pMultisampleState = &multisample;
    pipeline_info.pDepthStencilState = &depth_stencil;
    pipeline_info.pColorBlendState = &color_blend;
    pipeline_info.pDynamicState = &dynamic_state;
    pipeline_info.layout = pipeline_layout;
    pipeline_info.renderPass = VK_NULL_HANDLE;
    pipeline_info.subpass = 0;

    VkPipeline pipeline{ VK_NULL_HANDLE };

    if (!Check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &pipeline), "vkCreateGraphicsPipelines"))
    {
      return VK_NULL_HANDLE;
    }

    return pipeline;
  }

  Bool CreatePipelines()
  {
    for (Ui32 w = 0; w < 2; w++)
    {
      for (Ui32 c = 0; c < 3; c++)
      {
        if (mesh_pipelines[w][c] != VK_NULL_HANDLE)
        {
          vkDestroyPipeline(device, mesh_pipelines[w][c], nullptr);
          mesh_pipelines[w][c] = VK_NULL_HANDLE;
        }
      }
    }

    if (grid_pipeline != VK_NULL_HANDLE)
    {
      vkDestroyPipeline(device, grid_pipeline, nullptr);
      grid_pipeline = VK_NULL_HANDLE;
    }

    VkShaderModule mesh_vert{ VK_NULL_HANDLE };
    VkShaderModule mesh_frag{ VK_NULL_HANDLE };
    VkShaderModule grid_vert{ VK_NULL_HANDLE };
    VkShaderModule grid_frag{ VK_NULL_HANDLE };

    Bool ok{
      LoadShaderModule("mesh.vert.spv", mesh_vert) &&
      LoadShaderModule("mesh.frag.spv", mesh_frag) &&
      LoadShaderModule("grid.vert.spv", grid_vert) &&
      LoadShaderModule("grid.frag.spv", grid_frag)
    };

    if (ok)
    {
      const VkCullModeFlags cull_modes[3]{
        VK_CULL_MODE_NONE, VK_CULL_MODE_BACK_BIT, VK_CULL_MODE_FRONT_BIT
      };

      for (Ui32 w = 0; (w < 2) && ok; w++)
      {
        if ((w == 1) && (!wireframe_supported))
        {
          continue;
        }

        for (Ui32 c = 0; (c < 3) && ok; c++)
        {
          mesh_pipelines[w][c] = CreateGraphicsPipeline(
            mesh_vert, mesh_frag, true, w == 1, cull_modes[c], true
          );

          ok = (mesh_pipelines[w][c] != VK_NULL_HANDLE);
        }
      }

      if (ok)
      {
        grid_pipeline = CreateGraphicsPipeline(
          grid_vert, grid_frag, false, false, VK_CULL_MODE_NONE, false
        );

        ok = (grid_pipeline != VK_NULL_HANDLE);
      }
    }

    if (mesh_vert != VK_NULL_HANDLE)
    {
      vkDestroyShaderModule(device, mesh_vert, nullptr);
    }

    if (mesh_frag != VK_NULL_HANDLE)
    {
      vkDestroyShaderModule(device, mesh_frag, nullptr);
    }

    if (grid_vert != VK_NULL_HANDLE)
    {
      vkDestroyShaderModule(device, grid_vert, nullptr);
    }

    if (grid_frag != VK_NULL_HANDLE)
    {
      vkDestroyShaderModule(device, grid_frag, nullptr);
    }

    if (!ok)
    {
      return false;
    }

    pipeline_color_format = swapchain_format;
    pipeline_depth_format = depth_format;

    return true;
  }

  // ---------------------------------------------------------------------
  // Descriptors, default textures, frame resources
  // ---------------------------------------------------------------------

  Void WriteDescriptors(
    VkDescriptorSet set, Ui32 frame,
    VkSampler base_sampler, VkImageView base_view,
    VkSampler normal_sampler, VkImageView normal_view
  )
  {
    VkDescriptorBufferInfo buffer_info{ };

    buffer_info.buffer = frames[frame].uniform_buffer.buffer;
    buffer_info.offset = 0;
    buffer_info.range = sizeof(SceneUniforms);

    VkDescriptorImageInfo base_info{ };
    VkDescriptorImageInfo normal_info{ };

    base_info.sampler = base_sampler;
    base_info.imageView = base_view;
    base_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    normal_info.sampler = normal_sampler;
    normal_info.imageView = normal_view;
    normal_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet writes[3]{ };

    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = set;
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    writes[0].pBufferInfo = &buffer_info;

    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet = set;
    writes[1].dstBinding = 1;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[1].pImageInfo = &base_info;

    writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[2].dstSet = set;
    writes[2].dstBinding = 2;
    writes[2].descriptorCount = 1;
    writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[2].pImageInfo = &normal_info;

    vkUpdateDescriptorSets(device, 3, writes, 0, nullptr);
  }

  Bool CreateDefaultTextures()
  {
    const Ui8 white_pixel[4]{ 255, 255, 255, 255 };
    const Ui8 flat_normal_pixel[4]{ 128, 128, 255, 255 };

    if (!CreateTextureFromRGBA(1, 1, white_pixel, false, default_white, "default white"))
    {
      return false;
    }

    if (!CreateTextureFromRGBA(1, 1, flat_normal_pixel, false, default_normal, "default normal"))
    {
      return false;
    }

    // The 1x1 fallback textures never need mipmapping; the sampler created by
    // CreateTextureFromRGBA is valid for a single level.

    return true;
  }

  Bool CreateFrameResources()
  {
    VkDescriptorPoolSize pool_sizes[2]{ };

    pool_sizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    pool_sizes[0].descriptorCount = MAX_FRAMES;

    pool_sizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    pool_sizes[1].descriptorCount = MAX_FRAMES * 2;

    VkDescriptorPoolCreateInfo pool_info{ };

    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = MAX_FRAMES;
    pool_info.poolSizeCount = 2;
    pool_info.pPoolSizes = pool_sizes;

    if (!Check(vkCreateDescriptorPool(device, &pool_info, nullptr, &descriptor_pool), "vkCreateDescriptorPool"))
    {
      return false;
    }

    const VkDescriptorSetLayout layouts[MAX_FRAMES]{ descriptor_set_layout, descriptor_set_layout };
    VkDescriptorSet sets[MAX_FRAMES]{ };

    VkDescriptorSetAllocateInfo alloc_info{ };

    alloc_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc_info.descriptorPool = descriptor_pool;
    alloc_info.descriptorSetCount = MAX_FRAMES;
    alloc_info.pSetLayouts = layouts;

    if (!Check(vkAllocateDescriptorSets(device, &alloc_info, sets), "vkAllocateDescriptorSets"))
    {
      return false;
    }

    VkCommandBuffer command_buffers[MAX_FRAMES]{ };

    VkCommandBufferAllocateInfo command_info{ };

    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    command_info.commandPool = command_pool;
    command_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command_info.commandBufferCount = MAX_FRAMES;

    if (!Check(vkAllocateCommandBuffers(device, &command_info, command_buffers), "vkAllocateCommandBuffers"))
    {
      return false;
    }

    for (Ui32 i = 0; i < MAX_FRAMES; i++)
    {
      FrameData& frame{ frames[i] };

      frame.command_buffer = command_buffers[i];
      frame.descriptor_set = sets[i];

      VkFenceCreateInfo fence_info{ };

      fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;

      if (!Check(vkCreateFence(device, &fence_info, nullptr, &frame.fence), "vkCreateFence"))
      {
        return false;
      }

      VkSemaphoreCreateInfo semaphore_info{ };

      semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

      if (!Check(vkCreateSemaphore(device, &semaphore_info, nullptr, &frame.image_available), "vkCreateSemaphore"))
      {
        return false;
      }

      if (!CreateBuffer(
        sizeof(SceneUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        frame.uniform_buffer
      ))
      {
        return false;
      }

      if (!Check(
        vkMapMemory(device, frame.uniform_buffer.memory, 0, sizeof(SceneUniforms), 0, &frame.uniform_mapped),
        "vkMapMemory (uniform)"
      ))
      {
        return false;
      }

      WriteDescriptors(
        frame.descriptor_set, i,
        default_white.sampler, default_white.view,
        default_normal.sampler, default_normal.view
      );
    }

    return true;
  }

  // ---------------------------------------------------------------------
  // Materials and model resources
  // ---------------------------------------------------------------------

  Void DestroyMaterialSets()
  {
    material_sets.clear();

    if (material_pool != VK_NULL_HANDLE)
    {
      vkDestroyDescriptorPool(device, material_pool, nullptr);
      material_pool = VK_NULL_HANDLE;
    }
  }

  Bool BuildMaterialSets()
  {
    DestroyMaterialSets();

    const Ui32 material_count{ static_cast<Ui32>(materials.size()) };

    if (material_count == 0)
    {
      return true;
    }

    const Ui32 total{ MAX_FRAMES * material_count };

    VkDescriptorPoolSize pool_sizes[2]{ };

    pool_sizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    pool_sizes[0].descriptorCount = total;

    pool_sizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    pool_sizes[1].descriptorCount = total * 2;

    VkDescriptorPoolCreateInfo pool_info{ };

    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = total;
    pool_info.poolSizeCount = 2;
    pool_info.pPoolSizes = pool_sizes;

    if (!Check(vkCreateDescriptorPool(device, &pool_info, nullptr, &material_pool), "vkCreateDescriptorPool (materials)"))
    {
      return false;
    }

    const Darr<VkDescriptorSetLayout> layouts(total, descriptor_set_layout);

    material_sets.resize(total);

    VkDescriptorSetAllocateInfo alloc_info{ };

    alloc_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc_info.descriptorPool = material_pool;
    alloc_info.descriptorSetCount = total;
    alloc_info.pSetLayouts = layouts.data();

    if (!Check(vkAllocateDescriptorSets(device, &alloc_info, material_sets.data()), "vkAllocateDescriptorSets (materials)"))
    {
      DestroyMaterialSets();

      return false;
    }

    for (Ui32 frame = 0; frame < MAX_FRAMES; frame++)
    {
      for (Ui32 index = 0; index < material_count; index++)
      {
        const GpuMaterial& material{ materials[index] };
        const Bool has_base{ material.params.has_base_texture && material.base_texture.IsValid() };
        const Bool has_normal{ material.params.has_normal_texture && material.normal_texture.IsValid() };

        WriteDescriptors(
          material_sets[frame * material_count + index], frame,
          has_base ? material.base_texture.sampler : default_white.sampler,
          has_base ? material.base_texture.view : default_white.view,
          has_normal ? material.normal_texture.sampler : default_normal.sampler,
          has_normal ? material.normal_texture.view : default_normal.view
        );
      }
    }

    return true;
  }

  Void DestroyModelResources()
  {
    DestroyMaterialSets();

    for (GpuMaterial& material : materials)
    {
      if (material.base_texture.IsValid())
      {
        DestroyTexture(material.base_texture);
      }

      if (material.normal_texture.IsValid())
      {
        DestroyTexture(material.normal_texture);
      }
    }

    materials.clear();
    submeshes.clear();
    DestroyBuffer(vertex_buffer);
    DestroyBuffer(index_buffer);

    has_model = false;
    vertex_count = 0;
    triangle_count = 0;
    bounds_min = glm::vec3{ 0.0f };
    bounds_max = glm::vec3{ 0.0f };
    model_name.clear();
  }

  Bool LoadModel(const Fstp& path, Strn& error)
  {
    if (!initialized)
    {
      error = "Renderer is not initialized.";

      return false;
    }

    ModelData data{ };

    if (!LoadOBJ(path, data, error))
    {
      return false;
    }

    if (!data.IsValid())
    {
      error = "The model contains no renderable geometry.";

      return false;
    }

    if (!Check(vkDeviceWaitIdle(device), "vkDeviceWaitIdle"))
    {
      error = "Failed to wait for the device to become idle.";

      return false;
    }

    DestroyModelResources();

    const VkDeviceSize vertex_bytes{
      static_cast<VkDeviceSize>(data.vertices.size()) * sizeof(Vertex)
    };
    const VkDeviceSize index_bytes{
      static_cast<VkDeviceSize>(data.indices.size()) * sizeof(Ui32)
    };

    if (!UploadBuffer(
      data.vertices.data(), vertex_bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, vertex_buffer, "vertex buffer"
    ))
    {
      error = "Failed to upload vertex data to the GPU.";
      DestroyModelResources();

      return false;
    }

    if (!UploadBuffer(
      data.indices.data(), index_bytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, index_buffer, "index buffer"
    ))
    {
      error = "Failed to upload index data to the GPU.";
      DestroyModelResources();

      return false;
    }

    submeshes.reserve(data.submeshes.size());

    for (const Submesh& source : data.submeshes)
    {
      GpuSubmesh entry{ };

      entry.first_index = source.first_index;
      entry.index_count = source.index_count;
      entry.material = source.material;
      submeshes.push_back(entry);
    }

    materials.resize(data.materials.size());

    for (Ui32 i = 0; i < static_cast<Ui32>(data.materials.size()); i++)
    {
      const MaterialDesc& source{ data.materials[i] };
      GpuMaterial& material{ materials[i] };

      material.params.name = source.name;
      material.params.base_color = source.base_color;
      material.params.emissive = source.emissive;
      material.params.metallic = std::clamp(source.metallic, 0.0f, 1.0f);
      material.params.roughness = std::clamp(source.roughness, 0.04f, 1.0f);
      material.params.opacity = std::clamp(source.opacity, 0.0f, 1.0f);
      material.params.normal_strength = 1.0f;

      material.base_path = source.base_color_texture;
      material.normal_path = source.normal_texture;

      if (!source.base_color_texture.empty())
      {
        Strn load_error{ };

        if (LoadTextureFromFile(source.base_color_texture, material.base_texture, load_error))
        {
          material.params.has_base_texture = true;
          material.params.base_texture_label = NarrowPath(source.base_color_texture.filename());
        }
        else
        {
          VW_WARN("Material '{}': {}", source.name, load_error);
        }
      }

      if (!source.normal_texture.empty())
      {
        Strn load_error{ };

        if (LoadTextureFromFile(source.normal_texture, material.normal_texture, load_error))
        {
          material.params.has_normal_texture = true;
          material.params.normal_texture_label = NarrowPath(source.normal_texture.filename());
        }
        else
        {
          VW_WARN("Material '{}': {}", source.name, load_error);
        }
      }
    }

    if (materials.empty())
    {
      materials.push_back(GpuMaterial{ });
    }

    for (GpuSubmesh& submesh : submeshes)
    {
      if (submesh.material >= materials.size())
      {
        submesh.material = 0;
      }
    }

    bounds_min = data.bounds_min;
    bounds_max = data.bounds_max;
    vertex_count = static_cast<Ui32>(data.vertices.size());
    triangle_count = static_cast<Ui32>(data.indices.size() / 3);
    model_name = NarrowPath(path.filename());
    has_model = true;

    if (!BuildMaterialSets())
    {
      error = "Failed to create material descriptor sets.";
      DestroyModelResources();

      return false;
    }

    VW_INFO(
      "Loaded '{}' : {} vertices, {} triangles, {} submesh(es), {} material(s).",
      model_name, vertex_count, triangle_count,
      static_cast<Ui32>(submeshes.size()), static_cast<Ui32>(materials.size())
    );

    return true;
  }

  Void UnloadModel()
  {
    if ((!initialized) || (!has_model))
    {
      return;
    }

    if (Check(vkDeviceWaitIdle(device), "vkDeviceWaitIdle"))
    {
      DestroyModelResources();
    }
  }

  Bool SetMaterialTexture(Ui32 index, const Fstp& path, Bool normal_slot, Strn& error)
  {
    if ((!initialized) || (index >= materials.size()))
    {
      error = "Material index is out of range.";

      return false;
    }

    GpuTexture texture{ };

    if (!LoadTextureFromFile(path, texture, error))
    {
      return false;
    }

    if (!Check(vkDeviceWaitIdle(device), "vkDeviceWaitIdle"))
    {
      DestroyTexture(texture);
      error = "Failed to wait for the device to become idle.";

      return false;
    }

    GpuMaterial& material{ materials[index] };
    GpuTexture& slot{ normal_slot ? material.normal_texture : material.base_texture };
    const Strn label{ NarrowPath(path.filename()) };

    if (slot.IsValid())
    {
      DestroyTexture(slot);
    }

    slot = texture;

    if (normal_slot)
    {
      material.normal_path = path;
      material.params.has_normal_texture = true;
      material.params.normal_texture_label = label;
    }
    else
    {
      material.base_path = path;
      material.params.has_base_texture = true;
      material.params.base_texture_label = label;
    }

    if (!BuildMaterialSets())
    {
      error = "Failed to update material descriptors.";

      return false;
    }

    return true;
  }

  Void ClearMaterialTexture(Ui32 index, Bool normal_slot)
  {
    if ((!initialized) || (index >= materials.size()))
    {
      return;
    }

    if (!Check(vkDeviceWaitIdle(device), "vkDeviceWaitIdle"))
    {
      return;
    }

    GpuMaterial& material{ materials[index] };
    GpuTexture& slot{ normal_slot ? material.normal_texture : material.base_texture };

    if (slot.IsValid())
    {
      DestroyTexture(slot);
    }

    if (normal_slot)
    {
      material.normal_path.clear();
      material.params.has_normal_texture = false;
      material.params.normal_texture_label = "(none)";
    }
    else
    {
      material.base_path.clear();
      material.params.has_base_texture = false;
      material.params.base_texture_label = "(none)";
    }

    BuildMaterialSets();
  }

  // ---------------------------------------------------------------------
  // Frame loop
  // ---------------------------------------------------------------------

  static Fl32 NiceGridCell(Fl32 raw)
  {
    if (!(raw > 0.0f))
    {
      return 1.0f;
    }

    const Fl32 exponent{ std::floor(std::log10(raw)) };
    const Fl32 base{ std::pow(10.0f, exponent) };
    const Fl32 fraction{ raw / base };
    const Fl32 nice{
      (fraction < 1.5f) ? 1.0f :
      (fraction < 3.5f) ? 2.0f :
      (fraction < 7.5f) ? 5.0f : 10.0f
    };

    return nice * base;
  }

  Bool BeginFrame(const RenderSettings& settings)
  {
    if ((!initialized) || frame_active)
    {
      return false;
    }

    int width{ 0 };
    int height{ 0 };

    glfwGetFramebufferSize(window, &width, &height);

    if ((width <= 0) || (height <= 0))
    {
      return false;
    }

    if (glfwGetWindowAttrib(window, GLFW_ICONIFIED) == GLFW_TRUE)
    {
      return false;
    }

    if (
      pending_recreate || (swapchain == VK_NULL_HANDLE) ||
      (swapchain_extent.width != static_cast<Ui32>(width)) ||
      (swapchain_extent.height != static_cast<Ui32>(height))
    )
    {
      if (!RecreateSwapchain())
      {
        return false;
      }
    }

    FrameData& frame{ frames[frame_index] };

    if (!Check(vkWaitForFences(device, 1, &frame.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences"))
    {
      return false;
    }

    const VkResult acquire_result{ vkAcquireNextImageKHR(
      device, swapchain, UINT64_MAX, frame.image_available,
      VK_NULL_HANDLE, &image_index
    ) };

    if (acquire_result == VK_ERROR_OUT_OF_DATE_KHR)
    {
      pending_recreate = true;

      return false;
    }

    if ((acquire_result != VK_SUCCESS) && (acquire_result != VK_SUBOPTIMAL_KHR))
    {
      VW_ERROR("vkAcquireNextImageKHR failed (VkResult {}).", static_cast<int>(acquire_result));

      return false;
    }

    if (acquire_result == VK_SUBOPTIMAL_KHR)
    {
      pending_recreate = true;
    }

    if (!Check(vkResetFences(device, 1, &frame.fence), "vkResetFences"))
    {
      return false;
    }

    if (!Check(vkResetCommandBuffer(frame.command_buffer, 0), "vkResetCommandBuffer"))
    {
      return false;
    }

    VkCommandBufferBeginInfo begin_info{ };

    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    if (!Check(vkBeginCommandBuffer(frame.command_buffer, &begin_info), "vkBeginCommandBuffer"))
    {
      return false;
    }

    const VkCommandBuffer command_buffer{ frame.command_buffer };

    TransitionImage(
      command_buffer, swapchain_images[image_index], VK_IMAGE_ASPECT_COLOR_BIT,
      VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0,
      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
      VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT
    );

    const Bool has_stencil{
      (depth_aspect & VK_IMAGE_ASPECT_STENCIL_BIT) != 0
    };
    const VkImageLayout depth_layout{
      has_stencil ?
      VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL :
      VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL
    };

    TransitionImage(
      command_buffer, depth_images[image_index], depth_aspect,
      VK_IMAGE_LAYOUT_UNDEFINED, depth_layout,
      VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0,
      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
      VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
      VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
    );

    VkRenderingAttachmentInfo color_attachment{ };

    color_attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color_attachment.imageView = swapchain_views[image_index];
    color_attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color_attachment.clearValue.color.float32[0] = settings.clear_color.r;
    color_attachment.clearValue.color.float32[1] = settings.clear_color.g;
    color_attachment.clearValue.color.float32[2] = settings.clear_color.b;
    color_attachment.clearValue.color.float32[3] = 1.0f;

    VkRenderingAttachmentInfo depth_attachment{ };

    depth_attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    depth_attachment.imageView = depth_views[image_index];
    depth_attachment.imageLayout = depth_layout;
    depth_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth_attachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth_attachment.clearValue.depthStencil.depth = 1.0f;
    depth_attachment.clearValue.depthStencil.stencil = 0;

    VkRenderingInfo rendering_info{ };

    rendering_info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering_info.renderArea = { { 0, 0 }, swapchain_extent };
    rendering_info.layerCount = 1;
    rendering_info.colorAttachmentCount = 1;
    rendering_info.pColorAttachments = &color_attachment;
    rendering_info.pDepthAttachment = &depth_attachment;

    vkCmdBeginRendering(command_buffer, &rendering_info);

    VkViewport viewport{ };

    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = static_cast<Fl32>(swapchain_extent.width);
    viewport.height = static_cast<Fl32>(swapchain_extent.height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;

    VkRect2D scissor{ { 0, 0 }, swapchain_extent };

    vkCmdSetViewport(command_buffer, 0, 1, &viewport);
    vkCmdSetScissor(command_buffer, 0, 1, &scissor);

    active_command = command_buffer;
    frame_active = true;

    return true;
  }

  Void DrawScene(const SceneParams& scene, const RenderSettings& settings)
  {
    if ((!frame_active) || (active_command == VK_NULL_HANDLE))
    {
      return;
    }

    const VkCommandBuffer command_buffer{ active_command };
    FrameData& frame{ frames[frame_index] };

    glm::vec3 bounds_center{ 0.0f };
    Fl32 bounds_radius{ 2.0f };

    if (has_model)
    {
      bounds_center = (bounds_min + bounds_max) * 0.5f;
      bounds_radius = std::max(glm::length(bounds_max - bounds_min) * 0.5f, 0.01f);
    }

    // The light transform mirrors the model transform: 'position' places the
    // light around the model center and 'rotation' swings its direction
    // around the model, so both sliders reposition the light intuitively.
    const glm::vec3 light_rotation{ glm::radians(settings.light.rotation) };
    glm::mat4 light_matrix{ 1.0f };

    light_matrix = glm::rotate(light_matrix, light_rotation.z, glm::vec3{ 0.0f, 0.0f, 1.0f });
    light_matrix = glm::rotate(light_matrix, light_rotation.y, glm::vec3{ 0.0f, 1.0f, 0.0f });
    light_matrix = glm::rotate(light_matrix, light_rotation.x, glm::vec3{ 1.0f, 0.0f, 0.0f });

    glm::vec3 light_direction{ glm::mat3{ light_matrix } * settings.light.position };

    if (glm::dot(light_direction, light_direction) > 0.000001f)
    {
      light_direction = glm::normalize(light_direction);
    }
    else
    {
      light_direction = glm::vec3{ 0.0f, 1.0f, 0.0f };
    }

    SceneUniforms uniforms{ };

    uniforms.view_proj = scene.projection * scene.view;
    uniforms.inv_view_proj = glm::inverse(uniforms.view_proj);
    uniforms.camera_pos = glm::vec4{ scene.camera_position, 1.0f };
    uniforms.light_dir = glm::vec4{ light_direction, 0.0f };
    uniforms.light_color = glm::vec4{
      glm::pow(glm::max(settings.light_color, glm::vec3{ 0.0f }), glm::vec3{ 2.2f }) *
      std::max(settings.light_intensity, 0.0f),
      0.0f
    };
    uniforms.ambient_color = glm::vec4{
      glm::vec3{ 0.70f } * std::max(settings.ambient_intensity, 0.0f),
      0.0f
    };
    uniforms.grid_plane = glm::vec4{
      bounds_center.x,
      has_model ? bounds_min.y : 0.0f,
      bounds_center.z,
      NiceGridCell(bounds_radius / 10.0f)
    };
    uniforms.grid_fade = glm::vec4{
      bounds_radius * 3.0f, bounds_radius * 9.0f,
      std::clamp(settings.grid_opacity, 0.0f, 1.0f), 0.0f
    };

    std::memcpy(frame.uniform_mapped, &uniforms, sizeof(uniforms));

    const Bool draw_grid{
      settings.show_grid && (settings.grid_opacity > 0.001f) &&
      (grid_pipeline != VK_NULL_HANDLE)
    };
    const Bool draw_model{
      has_model && (!materials.empty()) &&
      (mesh_pipelines[0][0] != VK_NULL_HANDLE) &&
      (material_sets.size() >= static_cast<size_t>(MAX_FRAMES) * materials.size())
    };

    if (draw_model)
    {
      // The user transform (move, rotate, scale) pivots around the model's bounds
      // center, with auto-rotation spinning the model around its own vertical axis.
      const glm::vec3 rotation{ glm::radians(settings.transform.rotation) };
      const glm::vec3 scale{ glm::max(settings.transform.scale, glm::vec3{ 0.0001f }) };

      glm::mat4 model{
        glm::translate(
          glm::mat4{ 1.0f }, bounds_center + settings.transform.position
        )
      };
  
      model = glm::rotate(model, rotation.z, glm::vec3{ 0.0f, 0.0f, 1.0f });
      model = glm::rotate(model, rotation.y, glm::vec3{ 0.0f, 1.0f, 0.0f });
      model = glm::rotate(model, rotation.x, glm::vec3{ 1.0f, 0.0f, 0.0f });
      model = glm::scale(model, scale);
  
      if (settings.auto_rotate)
      {
        model = glm::rotate(
          model, scene.time * settings.auto_rotate_speed, glm::vec3{ 0.0f, 1.0f, 0.0f }
        );
      }
  
      model = glm::translate(model, -bounds_center);
  
      const Ui32 wireframe{ (settings.wireframe && wireframe_supported) ? 1u : 0u };
      const Ui32 cull{ std::min(settings.cull_mode, 2u) };
  
      VkPipeline pipeline{ mesh_pipelines[wireframe][cull] };
  
      if (pipeline == VK_NULL_HANDLE)
      {
        pipeline = mesh_pipelines[0][cull];
      }
  
      if (pipeline == VK_NULL_HANDLE)
      {
        pipeline = mesh_pipelines[0][0];
      }
  
      vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
  
      const VkDeviceSize vertex_offset{ 0 };
  
      vkCmdBindVertexBuffers(command_buffer, 0, 1, &vertex_buffer.buffer, &vertex_offset);
      vkCmdBindIndexBuffer(command_buffer, index_buffer.buffer, 0, VK_INDEX_TYPE_UINT32);
  
      const Ui32 material_count{ static_cast<Ui32>(materials.size()) };
  
      for (const GpuSubmesh& submesh : submeshes)
      {
        if ((submesh.index_count == 0) || (submesh.material >= material_count))
        {
          continue;
        }
  
        const GpuMaterial& material{ materials[submesh.material] };
        const Bool has_base{
          material.params.has_base_texture && material.base_texture.IsValid()
        };
        const Bool has_normal{
          material.params.has_normal_texture && material.normal_texture.IsValid()
        };
  
        PushConstants push{ };
  
        push.model = model;
        push.base_color = glm::vec4{ material.params.base_color, material.params.opacity };
        push.emissive = glm::vec4{ material.params.emissive, 1.0f };
        push.params = glm::vec4{
          material.params.metallic, material.params.roughness,
          material.params.normal_strength,
          static_cast<Fl32>((has_base ? 1 : 0) | (has_normal ? 2 : 0))
        };
  
        const VkDescriptorSet set{
          material_sets[frame_index * material_count + submesh.material]
        };
  
        vkCmdBindDescriptorSets(
          command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout,
          0, 1, &set, 0, nullptr
        );
        vkCmdPushConstants(
          command_buffer, pipeline_layout,
          VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
          0, sizeof(PushConstants), &push
        );
        vkCmdDrawIndexed(
          command_buffer, submesh.index_count, 1, submesh.first_index, 0, 0
        );
      }
    }

    // The grid does not write depth, so it is drawn after the opaque mesh.
    // Its depth test hides grid pixels behind the model, while grid pixels in
    // front of the model (where the model dips below the grid plane) blend
    // over the model instead of being painted underneath it.
    if (draw_grid)
    {
      vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, grid_pipeline);
      vkCmdBindDescriptorSets(
        command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout,
        0, 1, &frame.descriptor_set, 0, nullptr
      );
      vkCmdDraw(command_buffer, 3, 1, 0, 0);
    }
  }

  Void RenderImGui(Void* draw_data)
  {
    if ((!frame_active) || (active_command == VK_NULL_HANDLE) || (draw_data == nullptr))
    {
      return;
    }

    ImGui_ImplVulkan_RenderDrawData(
      static_cast<ImDrawData*>(draw_data), active_command
    );
  }

  Void EndFrame()
  {
    if (!frame_active)
    {
      return;
    }

    frame_active = false;

    const VkCommandBuffer command_buffer{ active_command };

    active_command = VK_NULL_HANDLE;

    FrameData& frame{ frames[frame_index] };

    vkCmdEndRendering(command_buffer);

    TransitionImage(
      command_buffer, swapchain_images[image_index], VK_IMAGE_ASPECT_COLOR_BIT,
      VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
      VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
      VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, 0
    );

    if (!Check(vkEndCommandBuffer(command_buffer), "vkEndCommandBuffer"))
    {
      return;
    }

    VkSemaphoreSubmitInfo wait_info{ };

    wait_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    wait_info.semaphore = frame.image_available;
    wait_info.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

    VkCommandBufferSubmitInfo command_info{ };

    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    command_info.commandBuffer = command_buffer;

    VkSemaphoreSubmitInfo signal_info{ };

    signal_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    signal_info.semaphore = render_finished[image_index];
    signal_info.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

    VkSubmitInfo2 submit_info{ };

    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit_info.waitSemaphoreInfoCount = 1;
    submit_info.pWaitSemaphoreInfos = &wait_info;
    submit_info.commandBufferInfoCount = 1;
    submit_info.pCommandBufferInfos = &command_info;
    submit_info.signalSemaphoreInfoCount = 1;
    submit_info.pSignalSemaphoreInfos = &signal_info;

    if (!Check(vkQueueSubmit2(queue, 1, &submit_info, frame.fence), "vkQueueSubmit2"))
    {
      return;
    }

    VkPresentInfoKHR present_info{ };

    present_info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present_info.waitSemaphoreCount = 1;
    present_info.pWaitSemaphores = &render_finished[image_index];
    present_info.swapchainCount = 1;
    present_info.pSwapchains = &swapchain;
    present_info.pImageIndices = &image_index;

    const VkResult present_result{ vkQueuePresentKHR(queue, &present_info) };

    if ((present_result == VK_ERROR_OUT_OF_DATE_KHR) || (present_result == VK_SUBOPTIMAL_KHR))
    {
      pending_recreate = true;
    }
    else if (present_result != VK_SUCCESS)
    {
      VW_ERROR("vkQueuePresentKHR failed (VkResult {}).", static_cast<int>(present_result));
    }

    frame_index = (frame_index + 1) % MAX_FRAMES;
  }

  // ---------------------------------------------------------------------
  // Lifecycle
  // ---------------------------------------------------------------------

  Bool Init(GLFWwindow* window_handle, Bool request_validation)
  {
    if (initialized)
    {
      return true;
    }

    window = window_handle;
    validation_enabled = request_validation;

    if (window == nullptr)
    {
      VW_ERROR("Renderer::Init requires a valid GLFW window.");

      return false;
    }

    const Bool ok{
      CreateInstance() &&
      Check(glfwCreateWindowSurface(instance, window, nullptr, &surface), "glfwCreateWindowSurface") &&
      PickPhysicalDevice() &&
      CreateDevice() &&
      CreateDescriptorLayout() &&
      CreateSwapchain() &&
      CreatePipelines() &&
      CreateDefaultTextures() &&
      CreateFrameResources()
    };

    if (!ok)
    {
      VW_ERROR("Renderer initialization failed.");

      Shutdown();

      return false;
    }

    info.validation_enabled = validation_enabled;
    info.wireframe_supported = wireframe_supported;
    swapchain_recreated = true;
    initialized = true;

    VW_INFO(
      "Renderer ready : {} | Vulkan {}.{}.{} | {} swapchain image(s) | validation {} | wireframe {}.",
      info.gpu_name,
      VK_API_VERSION_MAJOR(info.api_version),
      VK_API_VERSION_MINOR(info.api_version),
      VK_API_VERSION_PATCH(info.api_version),
      static_cast<Ui32>(swapchain_images.size()),
      validation_enabled ? "on" : "off",
      wireframe_supported ? "on" : "off"
    );

    return true;
  }

  Void Shutdown()
  {
    if (device != VK_NULL_HANDLE)
    {
      vkDeviceWaitIdle(device);

      DestroyModelResources();

      if (default_white.IsValid())
      {
        DestroyTexture(default_white);
      }

      if (default_normal.IsValid())
      {
        DestroyTexture(default_normal);
      }

      for (Ui32 i = 0; i < MAX_FRAMES; i++)
      {
        FrameData& frame{ frames[i] };

        if ((frame.uniform_mapped != nullptr) && (frame.uniform_buffer.memory != VK_NULL_HANDLE))
        {
          vkUnmapMemory(device, frame.uniform_buffer.memory);
          frame.uniform_mapped = nullptr;
        }

        DestroyBuffer(frame.uniform_buffer);

        if (frame.fence != VK_NULL_HANDLE)
        {
          vkDestroyFence(device, frame.fence, nullptr);
          frame.fence = VK_NULL_HANDLE;
        }

        if (frame.image_available != VK_NULL_HANDLE)
        {
          vkDestroySemaphore(device, frame.image_available, nullptr);
          frame.image_available = VK_NULL_HANDLE;
        }

        frame.command_buffer = VK_NULL_HANDLE;
        frame.descriptor_set = VK_NULL_HANDLE;
      }

      if (descriptor_pool != VK_NULL_HANDLE)
      {
        vkDestroyDescriptorPool(device, descriptor_pool, nullptr);
        descriptor_pool = VK_NULL_HANDLE;
      }

      for (Ui32 w = 0; w < 2; w++)
      {
        for (Ui32 c = 0; c < 3; c++)
        {
          if (mesh_pipelines[w][c] != VK_NULL_HANDLE)
          {
            vkDestroyPipeline(device, mesh_pipelines[w][c], nullptr);
            mesh_pipelines[w][c] = VK_NULL_HANDLE;
          }
        }
      }

      if (grid_pipeline != VK_NULL_HANDLE)
      {
        vkDestroyPipeline(device, grid_pipeline, nullptr);
        grid_pipeline = VK_NULL_HANDLE;
      }

      if (pipeline_layout != VK_NULL_HANDLE)
      {
        vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
        pipeline_layout = VK_NULL_HANDLE;
      }

      if (descriptor_set_layout != VK_NULL_HANDLE)
      {
        vkDestroyDescriptorSetLayout(device, descriptor_set_layout, nullptr);
        descriptor_set_layout = VK_NULL_HANDLE;
      }

      DestroySwapchainResources();

      if (command_pool != VK_NULL_HANDLE)
      {
        vkDestroyCommandPool(device, command_pool, nullptr);
        command_pool = VK_NULL_HANDLE;
      }

      vkDestroyDevice(device, nullptr);
      device = VK_NULL_HANDLE;
      queue = VK_NULL_HANDLE;
    }

    if (surface != VK_NULL_HANDLE)
    {
      vkDestroySurfaceKHR(instance, surface, nullptr);
      surface = VK_NULL_HANDLE;
    }

    if (debug_messenger != VK_NULL_HANDLE)
    {
      vkDestroyDebugUtilsMessengerEXT(instance, debug_messenger, nullptr);
      debug_messenger = VK_NULL_HANDLE;
    }

    if (instance != VK_NULL_HANDLE)
    {
      vkDestroyInstance(instance, nullptr);
      instance = VK_NULL_HANDLE;
    }

    initialized = false;
    frame_active = false;
    active_command = VK_NULL_HANDLE;
    frame_index = 0;
    image_index = 0;
    pending_recreate = false;
    swapchain_recreated = false;
    pipeline_color_format = VK_FORMAT_UNDEFINED;
    pipeline_depth_format = VK_FORMAT_UNDEFINED;
  }

  // ---------------------------------------------------------------------
  // Accessors
  // ---------------------------------------------------------------------

  Bool IsInitialized() const
  {
    return initialized;
  }

  Bool HasModel() const
  {
    return has_model;
  }

  Ui32 GetVertexCount() const
  {
    return vertex_count;
  }

  Ui32 GetTriangleCount() const
  {
    return triangle_count;
  }

  Ui32 GetSubmeshCount() const
  {
    return static_cast<Ui32>(submeshes.size());
  }

  Void GetBounds(glm::vec3& out_min, glm::vec3& out_max) const
  {
    out_min = bounds_min;
    out_max = bounds_max;
  }

  Ui32 GetMaterialCount() const
  {
    return static_cast<Ui32>(materials.size());
  }

  MaterialParams* GetMaterial(Ui32 index)
  {
    if (index >= materials.size())
    {
      return nullptr;
    }

    return &materials[index].params;
  }

  Bool WasSwapchainRecreated()
  {
    const Bool result{ swapchain_recreated };

    swapchain_recreated = false;

    return result;
  }

  Ui32 GetSwapchainImageCount() const
  {
    return static_cast<Ui32>(swapchain_images.size());
  }
};

Renderer::Renderer() : m_impl{ std::make_unique<Impl>() }
{
}

Renderer::~Renderer()
{
  Shutdown();
}

Bool Renderer::Init(GLFWwindow* window, Bool request_validation)
{
  return m_impl->Init(window, request_validation);
}

Void Renderer::Shutdown()
{
  m_impl->Shutdown();
}

Bool Renderer::IsInitialized() const
{
  return m_impl->IsInitialized();
}

Bool Renderer::LoadModel(const Fstp& path, Strn& error)
{
  return m_impl->LoadModel(path, error);
}

Void Renderer::UnloadModel()
{
  m_impl->UnloadModel();
}

Bool Renderer::HasModel() const
{
  return m_impl->HasModel();
}

Ui32 Renderer::GetVertexCount() const
{
  return m_impl->GetVertexCount();
}

Ui32 Renderer::GetTriangleCount() const
{
  return m_impl->GetTriangleCount();
}

Ui32 Renderer::GetSubmeshCount() const
{
  return m_impl->GetSubmeshCount();
}

Void Renderer::GetBounds(glm::vec3& bounds_min, glm::vec3& bounds_max) const
{
  m_impl->GetBounds(bounds_min, bounds_max);
}

Ui32 Renderer::GetMaterialCount() const
{
  return m_impl->GetMaterialCount();
}

MaterialParams* Renderer::GetMaterial(Ui32 index)
{
  return m_impl->GetMaterial(index);
}

Bool Renderer::SetMaterialBaseTexture(Ui32 index, const Fstp& path, Strn& error)
{
  return m_impl->SetMaterialTexture(index, path, false, error);
}

Bool Renderer::SetMaterialNormalTexture(Ui32 index, const Fstp& path, Strn& error)
{
  return m_impl->SetMaterialTexture(index, path, true, error);
}

Void Renderer::ClearMaterialBaseTexture(Ui32 index)
{
  m_impl->ClearMaterialTexture(index, false);
}

Void Renderer::ClearMaterialNormalTexture(Ui32 index)
{
  m_impl->ClearMaterialTexture(index, true);
}

Bool Renderer::BeginFrame(const RenderSettings& settings)
{
  return m_impl->BeginFrame(settings);
}

Void Renderer::DrawScene(const SceneParams& scene, const RenderSettings& settings)
{
  m_impl->DrawScene(scene, settings);
}

Void Renderer::RenderImGui(void* draw_data)
{
  m_impl->RenderImGui(draw_data);
}

Void Renderer::EndFrame()
{
  m_impl->EndFrame();
}

Bool Renderer::WasSwapchainRecreated()
{
  return m_impl->WasSwapchainRecreated();
}

Ui32 Renderer::GetSwapchainImageCount() const
{
  return m_impl->GetSwapchainImageCount();
}

const RendererInfo& Renderer::GetInfo() const
{
  return m_impl->info;
}

Void* Renderer::GetVulkanInstance() const
{
  return m_impl->instance;
}

Void* Renderer::GetVulkanPhysicalDevice() const
{
  return m_impl->physical_device;
}

Void* Renderer::GetVulkanDevice() const
{
  return m_impl->device;
}

Void* Renderer::GetVulkanQueue() const
{
  return m_impl->queue;
}

Ui32 Renderer::GetVulkanQueueFamily() const
{
  return m_impl->queue_family;
}

int Renderer::GetSwapchainFormat() const
{
  return static_cast<int>(m_impl->swapchain_format);
}

int Renderer::GetDepthFormat() const
{
  return static_cast<int>(m_impl->depth_format);
}

}
