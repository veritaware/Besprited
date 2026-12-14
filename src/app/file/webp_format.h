// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#pragma once

#include <cstdint>
#include <string>

namespace app
{

// Limits of the animations we load and save: the frames are kept unpacked in
// memory (4 bytes per canvas pixel and frame).
constexpr uint32_t kMaxWebPFrames = 1 << 16;
constexpr uint64_t kMaxWebPPixels = 1 << 28;

// Only reads the header.
bool is_animated_webp_file(const std::string& filename);

} // namespace app
