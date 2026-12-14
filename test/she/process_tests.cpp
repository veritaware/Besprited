// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#include "tests.h"

#include "she/process.h"

#include <chrono>
#include <thread>

using namespace std::chrono_literals;

namespace
{

// Waits for the process to finish (bounded), collecting its stderr.
int wait_for(she::Process& process, std::string& errorOutput)
{
  int exitCode = -1;
  for (int i = 0; i < 1000; ++i)
  {
    const bool exited = process.hasExited(&exitCode);
    errorOutput += process.readError();
    if (exited)
      return exitCode;
    std::this_thread::sleep_for(10ms);
  }
  ADD_FAILURE() << "the process didn't finish";
  return -1;
}

} // namespace

// "cmake -E" is our portable child process.
TEST(Process, ReturnsExitCodeAndPipesStderr)
{
  she::Process process;
  ASSERT_TRUE(process.start({BESPRITED_CMAKE_COMMAND, "-E", "cat", "does-not-exist"})) << process.error();

  std::string errorOutput;
  EXPECT_NE(0, wait_for(process, errorOutput));
  EXPECT_NE(std::string::npos, errorOutput.find("does-not-exist")) << errorOutput;
}

TEST(Process, PassesArgumentsWithoutAShell)
{
  she::Process process;
  ASSERT_TRUE(process.start({BESPRITED_CMAKE_COMMAND, "-E", "cat", "a \"b\" $HOME; c"})) << process.error();

  std::string errorOutput;
  EXPECT_NE(0, wait_for(process, errorOutput));
  EXPECT_NE(std::string::npos, errorOutput.find("$HOME; c")) << errorOutput;
}

TEST(Process, Kill)
{
  she::Process process;
  ASSERT_TRUE(process.start({BESPRITED_CMAKE_COMMAND, "-E", "sleep", "60"})) << process.error();
  EXPECT_FALSE(process.hasExited());

  process.kill();
  EXPECT_TRUE(process.hasExited());
}

TEST(Process, MissingBinary)
{
  she::Process process;
  EXPECT_FALSE(process.start({"./there-is-no-such-program"}));
  EXPECT_FALSE(process.error().empty());
  EXPECT_TRUE(she::find_executable("there-is-no-such-program").empty());
}
