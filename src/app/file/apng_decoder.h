// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace app
{

// Limit of width*height*frames of an animation, as a tiny file can declare a
// huge one.
constexpr uint64_t kMaxApngPixels = 1 << 28;

struct ApngFrame
{
  // The whole composited canvas, row by row, in the image's format.
  std::vector<uint8_t> pixels;
  int duration = 100; // In milliseconds
};

// Why a file couldn't be decoded. The messages are up to the caller.
enum class ApngError
{
  NotPng,
  InvalidDimensions,
  InvalidData
};

// Why only the default image of an animation was decoded.
enum class ApngDiscarded
{
  No,
  Damaged,
  TooLarge
};

struct ApngImage
{
  enum class Format
  {
    Rgba,  // 4 bytes per pixel
    Graya, // 2 bytes per pixel
    Indexed
  };

  int width = 0;
  int height = 0;
  Format format = Format::Rgba;
  std::vector<std::array<uint8_t, 4>> palette; // RGBA, only for Indexed
  bool opaque = false;                         // It can be a background layer
  bool animated = false;
  int plays = 0; // 0 = forever
  std::vector<ApngFrame> frames;
  ApngDiscarded discarded = ApngDiscarded::No;
  std::string damage; // Technical description, for the log

  int bytesPerPixel() const { return format == Format::Rgba ? 4 : format == Format::Graya ? 2 : 1; }
};

// True if the file is a PNG with an animation (acTL chunk).
bool is_apng_file(const std::string& filename);

// Decodes a whole PNG/APNG file. A PNG without animation gives one frame, and
// so does one with a discarded animation (its default image).
bool decode_apng(std::span<const uint8_t> file, bool oneFrame, ApngImage& output, ApngError& error);

} // namespace app
