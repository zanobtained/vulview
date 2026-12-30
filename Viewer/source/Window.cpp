#include "VW/Window.hpp"

#if defined(VW_PLATFORM_WINDOWS)

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#elif defined(VW_PLATFORM_LINUX)

#include <unistd.h>

#endif

namespace VW
{

namespace
{

Void GlfwErrorCallback(int code, Cstr description)
{
  VW_ERROR("GLFW error {}: {}", code, description != nullptr ? description : "");
}

}

Fstp GetExecutableDirectory()
{
  #if defined(VW_PLATFORM_WINDOWS)

  wchar_t buffer[MAX_PATH]{ 0 };

  if (GetModuleFileNameW(nullptr, buffer, MAX_PATH) == 0)
  {
    return std::filesystem::current_path();
  }

  return Fstp(buffer).parent_path();

  #elif defined(VW_PLATFORM_LINUX)

  std::error_code error{ };
  Fstp result{ std::filesystem::read_symlink("/proc/self/exe", error) };

  if (error)
  {
    return std::filesystem::current_path();
  }

  return result.parent_path();

  #else

  return std::filesystem::current_path();

  #endif
}

Bool Window::Create(Strv title, Ui32 width, Ui32 height)
{
  if (m_initialized)
  {
    return true;
  }

  glfwSetErrorCallback(GlfwErrorCallback);

  if (glfwInit() != GLFW_TRUE)
  {
    VW_ERROR("Failed to initialize GLFW.");

    return false;
  }

  glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
  glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);

  const Strn title_string{ title };

  m_handle = glfwCreateWindow(
    static_cast<int>(width), static_cast<int>(height), title_string.c_str(),
    nullptr, nullptr
  );

  if (m_handle == nullptr)
  {
    VW_ERROR("Failed to create the main window.");

    glfwTerminate();

    return false;
  }

  GLFWmonitor* monitor{ glfwGetPrimaryMonitor() };

  if (monitor != nullptr)
  {
    int area_x{ 0 };
    int area_y{ 0 };
    int area_width{ 0 };
    int area_height{ 0 };

    glfwGetMonitorWorkarea(monitor, &area_x, &area_y, &area_width, &area_height);

    if ((area_width > 0) && (area_height > 0))
    {
      glfwSetWindowPos(
        m_handle,
        area_x + ((area_width - static_cast<int>(width)) / 2),
        area_y + ((area_height - static_cast<int>(height)) / 2)
      );
    }
  }

  glfwSetWindowUserPointer(m_handle, this);

  glfwSetFramebufferSizeCallback(
    m_handle,
    [](GLFWwindow* handle, int new_width, int new_height) -> Void{
      Window* self{ static_cast<Window*>(glfwGetWindowUserPointer(handle)) };

      if ((self != nullptr) && self->OnResize)
      {
        self->OnResize(
          static_cast<Ui32>(new_width), static_cast<Ui32>(new_height)
        );
      }
    }
  );

  glfwSetDropCallback(
    m_handle,
    [](GLFWwindow* handle, int count, const char** paths) -> Void{
      Window* self{ static_cast<Window*>(glfwGetWindowUserPointer(handle)) };

      if ((self == nullptr) || !self->OnDrop)
      {
        return;
      }

      Darr<Strn> dropped{ };

      for (int i = 0; i < count; i++)
      {
        if (paths[i] != nullptr)
        {
          dropped.emplace_back(paths[i]);
        }
      }

      if (!dropped.empty())
      {
        self->OnDrop(dropped);
      }
    }
  );

  m_initialized = true;

  return true;
}

Void Window::Destroy()
{
  if (m_handle != nullptr)
  {
    glfwDestroyWindow(m_handle);

    m_handle = nullptr;
  }

  if (m_initialized)
  {
    glfwTerminate();

    m_initialized = false;
  }

  OnDrop = nullptr;
  OnResize = nullptr;
}

Bool Window::ShouldClose() const
{
  return (m_handle != nullptr) && (glfwWindowShouldClose(m_handle) == GLFW_TRUE);
}

Void Window::RequestClose()
{
  if (m_handle != nullptr)
  {
    glfwSetWindowShouldClose(m_handle, GLFW_TRUE);
  }
}

Void Window::SetTitle(Strv title)
{
  if (m_handle != nullptr)
  {
    const Strn title_string{ title };

    glfwSetWindowTitle(m_handle, title_string.c_str());
  }
}

Void Window::PollEvents()
{
  glfwPollEvents();
}

Void Window::WaitEvents()
{
  glfwWaitEvents();
}

Bool Window::IsMinimized() const
{
  if (m_handle == nullptr)
  {
    return true;
  }

  return glfwGetWindowAttrib(m_handle, GLFW_ICONIFIED) == GLFW_TRUE;
}

Void Window::FramebufferSize(Ui32& width, Ui32& height) const
{
  int framebuffer_width{ 0 };
  int framebuffer_height{ 0 };

  if (m_handle != nullptr)
  {
    glfwGetFramebufferSize(m_handle, &framebuffer_width, &framebuffer_height);
  }

  width = static_cast<Ui32>(framebuffer_width < 0 ? 0 : framebuffer_width);
  height = static_cast<Ui32>(framebuffer_height < 0 ? 0 : framebuffer_height);
}

Void Window::WindowSize(Ui32& width, Ui32& height) const
{
  int window_width{ 0 };
  int window_height{ 0 };

  if (m_handle != nullptr)
  {
    glfwGetWindowSize(m_handle, &window_width, &window_height);
  }

  width = static_cast<Ui32>(window_width < 0 ? 0 : window_width);
  height = static_cast<Ui32>(window_height < 0 ? 0 : window_height);
}

GLFWwindow* Window::Handle() const
{
  return m_handle;
}

}
