// SHE library
// Copyright (C) 2026 Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "she/process.h"

#include <SDL3/SDL.h>

#include <filesystem>
#include <string_view>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace she
{

namespace
{

SDL_Process* sdl_process(void* process)
{
  return static_cast<SDL_Process*>(process);
}

bool is_executable(const std::filesystem::path& path)
{
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec))
    return false;
#ifdef _WIN32
  return true;
#else
  return access(path.c_str(), X_OK) == 0;
#endif
}

} // namespace

Process::~Process()
{
  if (!m_process)
    return;

  kill();
  SDL_DestroyProcess(sdl_process(m_process));
}

bool Process::start(const std::vector<std::string>& args)
{
  if (m_process || args.empty())
    return false;

  std::vector<const char*> argv;
  for (const auto& arg : args)
    argv.push_back(arg.c_str());
  argv.push_back(nullptr);

  SDL_PropertiesID props = SDL_CreateProperties();
  SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
  SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
  SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_NULL);
  SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_APP);
  m_process = SDL_CreateProcessWithProperties(props);
  SDL_DestroyProperties(props);

  if (!m_process)
    m_error = SDL_GetError();
  return m_process != nullptr;
}

std::string Process::readError()
{
  std::string output;
  if (!m_process)
    return output;

  auto* stream = static_cast<SDL_IOStream*>(SDL_GetPointerProperty(SDL_GetProcessProperties(sdl_process(m_process)),
                                                                   SDL_PROP_PROCESS_STDERR_POINTER, nullptr));
  if (!stream)
    return output;

  char buffer[4096];
  // Bounded, so a child that never stops writing can't keep us here
  for (int i = 0; i < 64; ++i)
  {
    const size_t n = SDL_ReadIO(stream, buffer, sizeof(buffer));
    if (n == 0)
      break;
    output.append(buffer, n);
  }
  return output;
}

bool Process::hasExited(int* exitCode)
{
  return !m_process || SDL_WaitProcess(sdl_process(m_process), false, exitCode);
}

void Process::kill()
{
  if (hasExited())
    return;

  SDL_KillProcess(sdl_process(m_process), true);
  SDL_WaitProcess(sdl_process(m_process), true, nullptr);
}

std::string find_executable(const std::string& name)
{
  const char* env = SDL_getenv("PATH");
  if (!env)
    return {};

#ifdef _WIN32
  const char separator = ';';
  const std::string filename = name + ".exe";
#else
  const char separator = ':';
  const std::string& filename = name;
#endif

  std::string_view dirs = env;
  while (!dirs.empty())
  {
    const size_t end = dirs.find(separator);
    const std::string_view dir = dirs.substr(0, end);
    dirs.remove_prefix(end == std::string_view::npos ? dirs.size() : end + 1);

    const std::filesystem::path path = std::u8string(dir.begin(), dir.end());
    if (!path.is_absolute())
      continue;

    const std::filesystem::path candidate = path / std::u8string(filename.begin(), filename.end());
    if (is_executable(candidate))
    {
      const std::u8string result = candidate.u8string();
      return std::string(result.begin(), result.end());
    }
  }
  return {};
}

} // namespace she
