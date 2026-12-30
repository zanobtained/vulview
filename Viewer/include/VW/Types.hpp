#pragma once

#include <cstdint>
#include <filesystem>
#include <format>
#include <iostream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

namespace VW
{

using Void = void;
using Bool = bool;
using Char = char;

using Ui8  = std::uint8_t;
using Ui16 = std::uint16_t;
using Ui32 = std::uint32_t;
using Ui64 = std::uint64_t;

using Si32 = std::int32_t;
using Si64 = std::int64_t;

using Fl32 = float;
using Fl64 = double;

using Strn = std::string;
using Strv = std::string_view;
using Cstr = const char*;

using Fstp = std::filesystem::path;

template<typename T>
using Darr = std::vector<T>;

template<typename Key, typename Value, typename... Rest>
using Umap = std::unordered_map<Key, Value, Rest...>;

enum LogLevel : Ui32
{
  LOG_LEVEL_TRACE = 0,
  LOG_LEVEL_INFO  = 1,
  LOG_LEVEL_WARN  = 2,
  LOG_LEVEL_ERROR = 3
};

template<typename... A>
inline Void Log(LogLevel level, Strv message, A&&... arguments)
{
  constexpr Cstr color_table[4]{
    "\033[90m", "\033[36m", "\033[33m", "\033[31m"
  };
  constexpr Cstr level_table[4]{ "TRC", "INF", "WRN", "ERR" };

  Strn formatted{ };

  if constexpr (sizeof...(A) > 0)
  {
    formatted = std::vformat(message, std::make_format_args(arguments...));
  }
  else
  {
    formatted.assign(message);
  }

  std::cout << color_table[level] << "[VW][" << level_table[level] << "] " <<
  formatted << "\033[0m\n" << std::flush;
}

Fstp GetExecutableDirectory();

}

#define VW_TRACE(...) ::VW::Log(::VW::LOG_LEVEL_TRACE, __VA_ARGS__)
#define VW_INFO(...)  ::VW::Log(::VW::LOG_LEVEL_INFO,  __VA_ARGS__)
#define VW_WARN(...)  ::VW::Log(::VW::LOG_LEVEL_WARN,  __VA_ARGS__)
#define VW_ERROR(...) ::VW::Log(::VW::LOG_LEVEL_ERROR, __VA_ARGS__)
