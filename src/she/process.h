// SHE library
// Copyright (C) 2026 Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#pragma once

#include <string>
#include <vector>

namespace she
{

// A child process run without a shell. Its stderr is piped back to us, while
// stdin and stdout are connected to the null device.
class Process
{
public:
  Process() = default;
  ~Process(); // Kills the process if it's still running

  Process(const Process&) = delete;
  Process& operator=(const Process&) = delete;

  // args[0] is the path of the executable. All strings are UTF-8.
  bool start(const std::vector<std::string>& args);

  // Returns what the process wrote to stderr since the last call, without blocking.
  std::string readError();

  // Returns false while the process is still running.
  bool hasExited(int* exitCode = nullptr);

  void kill();

  // Why start() failed.
  const std::string& error() const { return m_error; }

private:
  void* m_process = nullptr;
  std::string m_error;
};

// Searches the PATH for an executable and returns its full path, or an empty
// string. Relative PATH entries (e.g. the current directory) are ignored.
std::string find_executable(const std::string& name);

} // namespace she
