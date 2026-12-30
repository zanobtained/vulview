#pragma once

#include "VW/Types.hpp"

#include <functional>

#include <GLFW/glfw3.h>

namespace VW
{

class Window
{
  public:

  using DropCallback = std::function<Void(const Darr<Strn>&)>;
  using ResizeCallback = std::function<Void(Ui32, Ui32)>;

  Bool Create(Strv title, Ui32 width, Ui32 height);
  Void Destroy();

  Bool ShouldClose() const;
  Void RequestClose();
  Void SetTitle(Strv title);

  Void PollEvents();
  Void WaitEvents();

  Bool IsMinimized() const;
  Void FramebufferSize(Ui32& width, Ui32& height) const;
  Void WindowSize(Ui32& width, Ui32& height) const;

  GLFWwindow* Handle() const;

  DropCallback OnDrop{ };
  ResizeCallback OnResize{ };

  private:

  GLFWwindow* m_handle{ nullptr };
  Bool m_initialized{ false };
};

}
