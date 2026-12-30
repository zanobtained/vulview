#include "Build.hxx"

namespace
{

// Copies every file under 'source' into 'destination' preserving the relative
// layout, skipping files that are already up to date.
BS::Void SynchronizeDirectory(const BS::Path& source, const BS::Path& destination)
{
  using namespace BS;

  std::error_code error{ };

  if (!std::filesystem::exists(source, error))
  {
    return;
  }

  for (
    const std::filesystem::directory_entry& entry :
    std::filesystem::recursive_directory_iterator(source, error)
  )
  {
    if (error)
    {
      PrintL(HINT_WARN, "Failed to walk '{}'.", source.generic_string());

      return;
    }

    if (!entry.is_regular_file())
    {
      continue;
    }

    const Path relative{ std::filesystem::relative(entry.path(), source, error) };
    const Path target{ destination/relative };

    if (error)
    {
      continue;
    }

    Bool should_copy{ !IsPathExists(target) };

    if (!should_copy)
    {
      should_copy = IsPathNewer(entry.path(), target);
    }

    if (should_copy)
    {
      std::filesystem::create_directories(target.parent_path(), error);
      std::filesystem::copy_file(
        entry.path(), target, std::filesystem::copy_options::overwrite_existing,
        error
      );

      if (error)
      {
        PrintL(
          HINT_WARN, "Failed to copy asset '{}'.", entry.path().generic_string()
        );
      }
    }
  }
}

}

BS::Void FORMULATE(BS::Desc& desc)
{
  using namespace BS;

  BinaryModule& sys{ desc.binary_modules.emplace_back() };

  {
    sys.identifier = "sys";

    if constexpr (WeOnPLID<PLID_WINDOWS>())
    {
      sys.pred_targets.insert(
        sys.pred_targets.end(),
        { "user32", "gdi32", "shell32", "comdlg32", "ole32" }
      );
    }
  }

  SourceModule& es{ desc.source_modules.emplace_back() };

  {
    es.identifier = "stb";
    es.output_name = "stb";

    es.output_type = OUTPUT_TYPE_STATIC_LIBRARY;

    es.source_files.push_back("External/stb/source/stb.c");

    es.include_paths[ACCESS_PUBLIC].push_back("External/stb/include");
  }

  SourceModule& ev{ desc.source_modules.emplace_back() };

  {
    ev.identifier = "volk";
    ev.output_name = "volk";

    ev.output_type = OUTPUT_TYPE_STATIC_LIBRARY;

    ev.source_files.push_back("External/volk/source/volk.c");

    ev.include_paths[ACCESS_PUBLIC].push_back("External/volk/include");

    if constexpr (WeOnPLID<PLID_WINDOWS>())
    {
      ev.definitions.all[ACCESS_PUBLIC].push_back("VK_USE_PLATFORM_WIN32_KHR");
    }

    if constexpr (WeOnPLID<PLID_LINUX>())
    {
      ev.definitions.all[ACCESS_PUBLIC].insert(
        ev.definitions.all[ACCESS_PUBLIC].end(),
        {
          "VK_USE_PLATFORM_WAYLAND_KHR",
          "VK_USE_PLATFORM_XLIB_KHR"
        }
      );
    }
  }

  SourceModule& eg{ desc.source_modules.emplace_back() };

  {
    eg.identifier = "glfw";
    eg.output_name = "glfw";

    eg.output_type = OUTPUT_TYPE_STATIC_LIBRARY;

    eg.source_files.insert(
      eg.source_files.end(),
      {
        "External/glfw/source/context.c",
        "External/glfw/source/init.c",
        "External/glfw/source/input.c",
        "External/glfw/source/monitor.c",
        "External/glfw/source/platform.c",
        "External/glfw/source/vulkan.c",
        "External/glfw/source/window.c",
        "External/glfw/source/egl_context.c",
        "External/glfw/source/osmesa_context.c",
        "External/glfw/source/null_init.c",
        "External/glfw/source/null_monitor.c",
        "External/glfw/source/null_window.c",
        "External/glfw/source/null_joystick.c"
      }
    );

    eg.include_paths[ACCESS_PRIVATE].push_back("External/glfw/source");
    eg.include_paths[ACCESS_PUBLIC].push_back("External/glfw/include");

    if constexpr (WeOnPLID<PLID_WINDOWS>())
    {
      eg.source_files.insert(
        eg.source_files.end(),
        {
          "External/glfw/source/win32_module.c",
          "External/glfw/source/win32_time.c",
          "External/glfw/source/win32_thread.c",
          "External/glfw/source/win32_init.c",
          "External/glfw/source/win32_joystick.c",
          "External/glfw/source/win32_monitor.c",
          "External/glfw/source/win32_window.c",
          "External/glfw/source/wgl_context.c"
        }
      );

      eg.definitions.all[ACCESS_PRIVATE].insert(
        eg.definitions.all[ACCESS_PRIVATE].end(),
        {
          "_GLFW_WIN32",
          "_UNICODE",
          "UNICODE",
          "_CRT_SECURE_NO_WARNINGS"
        }
      );
    }
    else if constexpr (WeOnPLID<PLID_LINUX>())
    {
      eg.source_files.insert(
        eg.source_files.end(),
        {
          "External/glfw/source/posix_module.c",
          "External/glfw/source/posix_time.c",
          "External/glfw/source/posix_thread.c",
          "External/glfw/source/posix_poll.c",
          "External/glfw/source/x11_init.c",
          "External/glfw/source/x11_monitor.c",
          "External/glfw/source/x11_window.c",
          "External/glfw/source/wl_init.c",
          "External/glfw/source/wl_monitor.c",
          "External/glfw/source/wl_window.c",
          "External/glfw/source/glx_context.c",
          "External/glfw/source/xkb_unicode.c",
          "External/glfw/source/linux_joystick.c"
        }
      );

      eg.include_paths[ACCESS_PRIVATE].push_back(
        "External/glfw/source/wayland-protocols"
      );

      eg.definitions.all[ACCESS_PRIVATE].insert(
        eg.definitions.all[ACCESS_PRIVATE].end(),
        {
          "_GLFW_X11",
          "_GLFW_WAYLAND",
          "_DEFAULT_SOURCE",
          "HAVE_MEMFD_CREATE"
        }
      );
    }
  }

  SourceModule& em{ desc.source_modules.emplace_back() };

  {
    em.identifier = "glm";
    em.output_name = "glm";

    em.output_type = OUTPUT_TYPE_STATIC_LIBRARY;

    em.cpp_standard = CPP_STANDARD_17;

    em.source_files.push_back("External/glm/source/glm.cpp");

    em.include_paths[ACCESS_PUBLIC].push_back("External/glm/include");
  }

  SourceModule& ei{ desc.source_modules.emplace_back() };

  {
    ei.identifier = "imgui";
    ei.output_name = "imgui";

    ei.output_type = OUTPUT_TYPE_STATIC_LIBRARY;

    ei.cpp_standard = CPP_STANDARD_17;

    ei.source_files.insert(
      ei.source_files.end(),
      {
        "External/imgui/source/imgui.cpp",
        "External/imgui/source/imgui_draw.cpp",
        "External/imgui/source/imgui_tables.cpp",
        "External/imgui/source/imgui_widgets.cpp",
        "External/imgui/source/imgui_demo.cpp",
        "External/imgui/source/imgui_impl_glfw.cpp",
        "External/imgui/source/imgui_impl_vulkan.cpp"
      }
    );

    ei.include_paths[ACCESS_PUBLIC].push_back("External/imgui/include");
    ei.include_paths[ACCESS_PUBLIC].push_back("External/imgui/include/backends");
    ei.include_paths[ACCESS_PUBLIC].push_back("External/volk/include");
    ei.include_paths[ACCESS_PRIVATE].push_back("External/imgui/include");
    ei.include_paths[ACCESS_PRIVATE].push_back("External/imgui/include/backends");
    ei.include_paths[ACCESS_PRIVATE].push_back("External/glfw/include");
    ei.include_paths[ACCESS_PRIVATE].push_back("External/volk/include");

    ei.definitions.all[ACCESS_PUBLIC].push_back("IMGUI_IMPL_VULKAN_USE_VOLK");
    ei.definitions.all[ACCESS_PRIVATE].push_back("GLFW_INCLUDE_NONE");
    ei.definitions.all[ACCESS_PRIVATE].push_back("IMGUI_IMPL_VULKAN_USE_VOLK");
    ei.definitions.all[ACCESS_PRIVATE].push_back("_CRT_SECURE_NO_WARNINGS");

    ei.source_dependencies.insert(
      ei.source_dependencies.end(), { &eg, &ev }
    );
  }

  SourceModule& evw{ desc.source_modules.emplace_back() };

  {
    evw.identifier = "viewer";
    evw.output_name = "viewer";

    evw.output_type = OUTPUT_TYPE_STATIC_LIBRARY;

    evw.cpp_standard = CPP_STANDARD_20;

    evw.source_files.insert(
      evw.source_files.end(),
      {
        "Viewer/source/Window.cpp",
        "Viewer/source/Model.cpp",
        "Viewer/source/Camera.cpp",
        "Viewer/source/Renderer.cpp"
      }
    );

    evw.include_paths[ACCESS_PUBLIC].push_back("Viewer/include");
    evw.include_paths[ACCESS_PRIVATE].push_back("Viewer/include");

    evw.include_paths[ACCESS_PRIVATE].push_back("External/imgui/include");
    evw.include_paths[ACCESS_PRIVATE].push_back("External/imgui/include/backends");

    evw.definitions.all[ACCESS_PUBLIC].push_back("GLFW_INCLUDE_NONE");
    evw.definitions.all[ACCESS_PUBLIC].push_back("VW_PLATFORM_DESKTOP");

    evw.definitions.part[CONFIG_DEB][ACCESS_PUBLIC].push_back("VW_DEBUG");

    if constexpr (WeOnPLID<PLID_WINDOWS>())
    {
      evw.definitions.all[ACCESS_PUBLIC].push_back("VW_PLATFORM_WINDOWS");

      evw.binary_dependencies.push_back(&sys);
    }

    if constexpr (WeOnPLID<PLID_LINUX>())
    {
      evw.definitions.all[ACCESS_PUBLIC].push_back("VW_PLATFORM_LINUX");
    }

    if constexpr (WeOnTCID<TCID_CLANG>())
    {
      evw.definitions.all[ACCESS_PUBLIC].push_back("VW_COMPILER_CLANG");
    }

    if constexpr (WeOnTCID<TCID_MSVC>())
    {
      evw.definitions.all[ACCESS_PUBLIC].push_back("VW_COMPILER_MSVC");
    }

    if constexpr (WeOnTCID<TCID_GCC>())
    {
      evw.definitions.all[ACCESS_PUBLIC].push_back("VW_COMPILER_GCC");
    }

    evw.source_dependencies.insert(
      evw.source_dependencies.end(), { &es, &ev, &eg, &em }
    );
  }

  SourceModule& eap{ desc.source_modules.emplace_back() };

  {
    eap.identifier = "app";
    eap.output_name = "viewer";

    eap.output_type = OUTPUT_TYPE_EXECUTABLE;

    eap.cpp_standard = CPP_STANDARD_20;

    eap.source_files.push_back("App/source/App.cpp");

    eap.include_paths[ACCESS_PRIVATE].push_back("Viewer/include");
    eap.include_paths[ACCESS_PRIVATE].push_back("External/imgui/include");
    eap.include_paths[ACCESS_PRIVATE].push_back("External/imgui/include/backends");

    eap.definitions.all[ACCESS_PRIVATE].push_back("_CRT_SECURE_NO_WARNINGS");

    if constexpr (WeOnPLID<PLID_WINDOWS>())
    {
      eap.binary_dependencies.push_back(&sys);
    }

    eap.source_dependencies.insert(
      eap.source_dependencies.end(),
      { &evw, &ei, &es, &ev, &eg, &em }
    );
  }
}

BS::Void EXTEND(BS::Annex& annex)
{
  using namespace BS;

  annex.instructions[STAGE_POST_LAUNCH] = []() -> Void{
    const Path out_dir{ CONFIGURED_OUT_DIRECTORY[STATE_CONFIG] };

    struct ShaderJob
    {
      Strv source;
      Strv stage;
      Strv output;
    };

    const ShaderJob jobs[]{
      { "Viewer/asset/shaders/mesh.vert", "vertex", "mesh.vert.spv" },
      { "Viewer/asset/shaders/mesh.frag", "fragment", "mesh.frag.spv" },
      { "Viewer/asset/shaders/grid.vert", "vertex", "grid.vert.spv" },
      { "Viewer/asset/shaders/grid.frag", "fragment", "grid.frag.spv" }
    };

    for (const ShaderJob& job : jobs)
    {
      const Path input{ job.source };
      const Path output{ out_dir/job.output };

      Bool should_compile{ !IsPathExists(output) };

      if (!should_compile)
      {
        should_compile = IsPathNewer(input, output);
      }

      if (!should_compile)
      {
        continue;
      }

      PrintL(HINT_INFO, "Compiling shader '{}'.", job.source);

      Strn console_output{ };
      Exst code{ 1 };

      ExecuteChildProcess(
        std::format(
          "glslc -fshader-stage={} -O -o {} {}",
          job.stage,
          QuoteString(output.generic_string()),
          QuoteString(input.generic_string())
        ),
        console_output, code
      );

      if (code != EXIT_SUCCESS)
      {
        PrintL(
          HINT_ERROR, "Shader '{}' failed to compile :\n{}",
          job.source, console_output
        );
      }
    }

    SynchronizeDirectory(Path("Assets"), out_dir/"Assets");
  };
}

BS_DEFINE_PROGRAM(FORMULATE, EXTEND);
