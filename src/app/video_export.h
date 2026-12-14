// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#pragma once

#include "doc/anidir.h"
#include "doc/color.h"
#include "doc/frame.h"
#include "gfx/size.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace doc
{
class Sprite;
}

// Animation export to video through an external ffmpeg.
namespace app::video
{

enum class Format
{
  MP4,
  WEBM,
};

constexpr int kMaxScale = 16;
constexpr int kMaxLoops = 100;

struct Options
{
  std::string filename; // UTF-8
  Format format = Format::MP4;
  int scale = 0; // 0 = automatic
  int loops = 1;
  bool lossless = false;
  bool alpha = false; // WebM only
  doc::color_t background = doc::rgba(0, 0, 0, 255);
  doc::frame_t fromFrame = 0;
  doc::frame_t toFrame = 0;
  doc::AniDir aniDir = doc::AniDir::FORWARD;
};

struct Frame
{
  std::string file; // Relative to the ffconcat list
  int duration = 0; // Milliseconds
};

Format format_from_filename(const std::string& filename);

// Returns the scale factor to use: the requested one (or, for 0, the smallest
// one making the short side at least 512 pixels), rounded up to an even number
// for MP4, as 4:2:0 subsampling needs even dimensions.
int resolve_scale(const gfx::Size& size, int scale, Format format);

// Frames of one loop of the animation, in playback order.
std::vector<doc::frame_t> frame_sequence(doc::frame_t from, doc::frame_t to, doc::AniDir aniDir);

// Contents of the ffconcat script that lists the frames with their durations.
std::string concat_script(const std::vector<Frame>& frames);

std::vector<std::string> ffmpeg_arguments(const std::string& ffmpeg, const std::string& listFile,
                                          const std::string& outputFile, const Options& options);

// Extracts the encoded time in microseconds from a "-progress" line, or -1.
int64_t parse_progress(const std::string& line);

// Returns the ffmpeg to run: the given path if it isn't empty, otherwise the
// one found in the PATH. An empty string means that there is none.
std::string find_ffmpeg(const std::string& configuredPath);

struct Callbacks
{
  std::function<void(double)> progress;
  std::function<bool()> isCanceled;
};

// Renders the visible layers of the sprite and encodes them. Returns false if
// it was canceled, and throws std::runtime_error on failure. The output file is
// only replaced on success.
bool export_video(const doc::Sprite* sprite, const std::string& ffmpeg, const Options& options,
                  const Callbacks& callbacks = {});

} // namespace app::video
