// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "app/video_export.h"

#include "app/file/png_codec.h"
#include "app/modules/i18n.h"
#include "base/path.h"
#include "base/string.h"
#include "doc/blend_funcs.h"
#include "doc/image.h"
#include "doc/sprite.h"
#include "render/render.h"
#include "she/process.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <stdexcept>
#include <thread>

namespace app::video
{

namespace
{

namespace fs = std::filesystem;
using namespace std::chrono_literals;

constexpr int kAutoScaleShortSide = 512;
constexpr int kMaxOutputSide = 8192;
constexpr size_t kMaxVideoFrames = 100000;
constexpr size_t kEstimateFrames = 120;
constexpr size_t kEstimatePixels = size_t(1) << 27; // Of all sampled frames
constexpr uintmax_t kMaxTempBytes = uintmax_t(2) << 30;
// ffmpeg is killed if it doesn't encode anything for this long
constexpr auto kStallTimeout = 10min;

fs::path to_path(const std::string& utf8)
{
  return fs::path(std::u8string(utf8.begin(), utf8.end()));
}

std::string to_utf8(const fs::path& path)
{
  const std::u8string s = path.u8string();
  return std::string(s.begin(), s.end());
}

class TempDir
{
public:
  TempDir()
  {
    std::random_device random;
    std::error_code ec;
    const fs::path base = fs::temp_directory_path(ec);
    for (int i = 0; i < 16 && !ec; ++i)
    {
      const fs::path path = base / ("besprited-video-" + std::to_string(random()));
      if (fs::create_directory(path, ec))
      {
        fs::permissions(path, fs::perms::owner_all, ec);
        m_path = path;
        return;
      }
    }
    throw std::runtime_error(i18n("Cannot create a temporary folder"));
  }

  ~TempDir()
  {
    std::error_code ec;
    fs::remove_all(m_path, ec);
  }

  const fs::path& path() const { return m_path; }

private:
  fs::path m_path;
};

// Removes the partial output unless it was moved into place.
class PartialFile
{
public:
  explicit PartialFile(fs::path path)
    : m_path(std::move(path))
  {
  }

  ~PartialFile()
  {
    std::error_code ec;
    fs::remove(m_path, ec);
  }

private:
  fs::path m_path;
};

void write_file(const fs::path& path, const void* data, size_t size)
{
  std::ofstream file(path, std::ios::binary);
  file.write(static_cast<const char*>(data), size);
  file.close();
  if (!file)
    throw std::runtime_error(i18n("Cannot write the temporary files of the video"));
}

// "key=value", where only the value may be padded with spaces
bool is_progress_line(const std::string& line)
{
  const size_t equals = line.find('=');
  return equals != std::string::npos && line.find(' ') > equals;
}

// Nearest-neighbor upscale, composited over the background unless "alpha" is set.
void scale_frame(const doc::Image* src, doc::Image* dst, int scale, bool alpha, doc::color_t background)
{
  for (int y = 0; y < src->height(); ++y)
  {
    auto srcRow = reinterpret_cast<const uint32_t*>(src->getPixelAddress(0, y));
    auto dstRow = reinterpret_cast<uint32_t*>(dst->getPixelAddress(0, y * scale));
    uint32_t* out = dstRow;
    for (int x = 0; x < src->width(); ++x)
    {
      uint32_t color = srcRow[x];
      if (!alpha)
        color = doc::rgba_blender_normal(background, color, 255);
      out = std::fill_n(out, scale, color);
    }
    for (int i = 1; i < scale; ++i)
      std::copy(dstRow, out, reinterpret_cast<uint32_t*>(dst->getPixelAddress(0, y * scale + i)));
  }
}

} // namespace

Format format_from_filename(const std::string& filename)
{
  return base::string_to_lower(base::get_file_extension(filename)) == "webm" ? Format::WEBM : Format::MP4;
}

int resolve_scale(const gfx::Size& size, int scale, Format format)
{
  const int shortSide = std::max(1, std::min(size.w, size.h));
  const int longSide = std::max({1, size.w, size.h});
  const int requested = scale;
  const bool automatic = (scale <= 0);

  if (automatic)
    scale = (kAutoScaleShortSide + shortSide - 1) / shortSide;
  scale = std::clamp(scale, 1, kMaxScale);
  if (format == Format::MP4 || automatic)
    scale += scale % 2;

  // Don't let the automatic scale blow up long and thin sprites
  if (automatic)
  {
    while (scale > 2 && longSide * scale > kMaxOutputSide)
      scale -= 2;
  }

  // Huge sprites can still be exported at 1x if their size allows it
  const bool fitsUnscaled = (format == Format::WEBM || (size.w % 2 == 0 && size.h % 2 == 0));
  if (scale == 2 && (automatic || requested == 1) && longSide * scale > kMaxOutputSide && fitsUnscaled)
    scale = 1;
  return scale;
}

int crf_for_quality(int quality, Format format)
{
  // The default quality maps to a visually lossless CRF of each encoder
  const int normal = (format == Format::MP4 ? 12 : 18);
  const int worst = (format == Format::MP4 ? 51 : 63);
  quality = std::clamp(quality, 1, 100);
  if (quality >= kDefaultQuality)
  {
    // CRF 0 is left for the lossless mode
    return std::max(1, (normal * (100 - quality) + (100 - kDefaultQuality) / 2) / (100 - kDefaultQuality));
  }
  return normal + ((worst - normal) * (kDefaultQuality - quality) + (kDefaultQuality - 1) / 2) / (kDefaultQuality - 1);
}

std::vector<doc::frame_t> frame_sequence(doc::frame_t from, doc::frame_t to, doc::AniDir aniDir)
{
  std::vector<doc::frame_t> frames;
  for (doc::frame_t f = from; f <= to; ++f)
    frames.push_back(f);

  if (aniDir == doc::AniDir::REVERSE)
    std::reverse(frames.begin(), frames.end());
  else if (aniDir == doc::AniDir::PING_PONG)
  {
    // The ends aren't repeated, so the loop is seamless
    for (doc::frame_t f = to - 1; f > from; --f)
      frames.push_back(f);
  }
  return frames;
}

std::string concat_script(const std::vector<Frame>& frames)
{
  std::string script = "ffconcat version 1.0\n";
  const auto add = [&script](const std::string& file, int duration)
  {
    // The default input rate (25 fps) would round the timestamps
    script += "file " + file + "\noption framerate 1000\nduration " + std::to_string(duration / 1000) + "." +
              std::to_string(1000 + duration % 1000).substr(1) + "\n";
  };

  for (size_t i = 0; i < frames.size(); ++i)
  {
    const int duration = std::max(1, frames[i].duration);
    // ffmpeg ignores the duration of the last entry, so we end with a 1ms
    // repetition of the last frame.
    if (i + 1 == frames.size() && duration > 1)
    {
      add(frames[i].file, duration - 1);
      add(frames[i].file, 1);
    }
    else
      add(frames[i].file, duration);
  }
  return script;
}

std::vector<std::string> ffmpeg_arguments(const std::string& ffmpeg, const std::string& listFile,
                                          const std::string& outputFile, const Options& options)
{
  const bool mp4 = (options.format == Format::MP4);
  const bool alpha = (!mp4 && options.alpha);
  const std::string pixelFormat = (alpha ? "yuva420p" : "yuv420p");

  // The "file:" prefix keeps a path from being taken as an option or a URL
  std::vector<std::string> args = {
      ffmpeg,
      "-hide_banner",
      "-nostdin",
      "-nostats",
      "-v",
      "error",
      "-progress",
      "pipe:2",
      "-y",
      "-f",
      "concat",
      "-safe",
      "0",
      "-i",
      "file:" + listFile,
      "-fps_mode",
      "vfr",
      "-an",
      // Convert with the matrix we tag the stream with
      "-vf",
      "scale=out_color_matrix=bt709:out_range=tv,format=" + pixelFormat,
  };

  const auto add = [&args](std::initializer_list<const char*> more)
  { args.insert(args.end(), more.begin(), more.end()); };
  const auto addRateControl = [&args, &options](const std::string& crf)
  {
    if (options.bitrate > 0)
      args.insert(args.end(), {"-b:v", std::to_string(std::clamp(options.bitrate, kMinBitrate, kMaxBitrate)) + "k"});
    else
      args.insert(args.end(), {"-crf", crf});
  };
  const std::string crf = std::to_string(crf_for_quality(options.quality, options.format));

  if (mp4)
  {
    add({"-c:v", "libx264"});
    if (options.lossless)
      add({"-qp", "0"});
    else
      addRateControl(crf);
    // B-frames would cut the duration of the last frames
    add({"-preset", "slow", "-bf", "0", "-video_track_timescale", "1000", "-movflags", "+faststart"});
  }
  else
  {
    add({"-c:v", "libvpx-vp9"});
    if (options.lossless)
      add({"-lossless", "1"});
    else
    {
      addRateControl(crf);
      // Without this, the CRF is capped by the default bitrate
      if (options.bitrate <= 0)
        add({"-b:v", "0"});
    }
    if (alpha)
      add({"-auto-alt-ref", "0"});
    add({"-row-mt", "1"});
  }

  add({"-enc_time_base", "1/1000", "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709",
       "-color_range", "tv", "-f"});
  args.push_back(mp4 ? "mp4" : "webm");
  args.push_back("file:" + outputFile);
  return args;
}

int64_t parse_progress(const std::string& line)
{
  const std::string key = "out_time_us=";
  if (line.compare(0, key.size(), key) != 0)
    return -1;

  const char* value = line.c_str() + key.size();
  char* end = nullptr;
  const long long us = std::strtoll(value, &end, 10);
  return (end == value || us < 0 ? -1 : us);
}

std::string find_ffmpeg(const std::string& configuredPath)
{
  std::error_code ec;
  if (!configuredPath.empty())
    return fs::is_regular_file(to_path(configuredPath), ec) ? configuredPath : std::string();

  std::string path = she::find_executable("ffmpeg");
#ifdef __APPLE__
  // Apps opened from the Finder don't get the PATH of the shell
  for (const char* candidate : {"/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg"})
  {
    if (path.empty() && fs::is_regular_file(candidate, ec))
      path = candidate;
  }
#endif
  return path;
}

namespace
{

// Encodes at most "maxFrames" frames of the video. "sampled" receives the
// encoded and the whole duration.
bool encode_video(const doc::Sprite* sprite, const std::string& ffmpeg, const Options& options,
                  const Callbacks& callbacks, size_t maxFrames, double* sampledShare = nullptr)
{
  const auto canceled = [&callbacks] { return callbacks.isCanceled && callbacks.isCanceled(); };
  const auto progress = [&callbacks](double value)
  {
    if (callbacks.progress)
      callbacks.progress(value);
  };

  // Everything else would be overwritten with MP4 data
  const std::string extension = base::string_to_lower(base::get_file_extension(options.filename));
  if (extension != "mp4" && extension != "webm")
    throw std::runtime_error(i18n("The video filename must end with .mp4 or .webm"));

  if (options.fromFrame < 0 || options.toFrame > sprite->lastFrame() || options.fromFrame > options.toFrame)
    throw std::runtime_error(i18n("Invalid frame range"));

  const gfx::Size size(sprite->width(), sprite->height());
  const int scale = resolve_scale(size, options.scale, options.format);
  if (size.w * scale > kMaxOutputSide || size.h * scale > kMaxOutputSide)
    throw std::runtime_error(i18n("The video is too large, reduce the scale."));

  const std::vector<doc::frame_t> sequence = frame_sequence(options.fromFrame, options.toFrame, options.aniDir);
  const int loops = std::clamp(options.loops, 1, kMaxLoops);
  if (sequence.size() * loops > kMaxVideoFrames)
    throw std::runtime_error(i18n("The video has too many frames, reduce the number of loops."));

  const TempDir tempDir;
  const bool alpha = (options.format == Format::WEBM && options.alpha);
  const doc::color_t background = options.background | doc::rgba_a_mask;

  // The frames of the video, in playback order
  std::vector<doc::frame_t> timeline;
  int64_t totalMs = 0; // Of the encoded frames
  int64_t wholeMs = 0;
  std::vector<bool> used(options.toFrame - options.fromFrame + 1, false);
  for (int loop = 0; loop < loops; ++loop)
  {
    for (doc::frame_t frame : sequence)
    {
      const int duration = std::max(1, sprite->frameDuration(frame));
      wholeMs += duration;
      if (timeline.size() < maxFrames)
      {
        timeline.push_back(frame);
        totalMs += duration;
        used[frame - options.fromFrame] = true;
      }
    }
  }
  // A bitrate spends bytes on time, otherwise they depend on the number of frames
  if (sampledShare)
  {
    *sampledShare = (options.bitrate > 0 && !options.lossless) ? double(totalMs) / wholeMs
                                                               : double(timeline.size()) / (sequence.size() * loops);
  }

  // Rendering is the first half of the progress bar, encoding the second one
  std::vector<std::string> files(used.size());
  std::unique_ptr<doc::Image> image(doc::Image::create(doc::IMAGE_RGB, size.w, size.h));
  std::unique_ptr<doc::Image> scaled(doc::Image::create(doc::IMAGE_RGB, size.w * scale, size.h * scale));
  std::vector<uint8_t> png;
  uintmax_t totalBytes = 0;
  render::Render render;
  render.setBgType(render::BgType::NONE);

  for (size_t i = 0; i < files.size(); ++i)
  {
    if (canceled())
      return false;
    if (!used[i])
      continue;

    image->clear(0);
    render.renderSprite(image.get(), sprite, options.fromFrame + doc::frame_t(i));
    scale_frame(image.get(), scaled.get(), scale, alpha, background);

    if (!encode_png(scaled.get(), scaled->bounds(), alpha ? PNG_COLOR_TYPE_RGB_ALPHA : PNG_COLOR_TYPE_RGB, {}, {}, png))
      throw std::runtime_error(i18n("Cannot write the temporary files of the video"));

    totalBytes += png.size();
    if (totalBytes > kMaxTempBytes)
      throw std::runtime_error(i18n("The video is too large, reduce the scale."));

    files[i] = "frame" + std::to_string(i) + ".png";
    write_file(tempDir.path() / files[i], png.data(), png.size());
    progress(0.5 * (i + 1) / files.size());
  }

  std::vector<Frame> frames;
  for (doc::frame_t frame : timeline)
    frames.push_back({files[frame - options.fromFrame], std::max(1, sprite->frameDuration(frame))});

  const fs::path listFile = tempDir.path() / "frames.ffconcat";
  const std::string script = concat_script(frames);
  write_file(listFile, script.data(), script.size());

  // Encode next to the destination, so a failure keeps the existing file
  const fs::path output = fs::absolute(to_path(options.filename));
  fs::path partial = output;
  partial += ".part";
  const PartialFile partialGuard(partial);

  she::Process process;
  if (!process.start(ffmpeg_arguments(ffmpeg, to_utf8(listFile), to_utf8(partial), options)))
    throw std::runtime_error(i18n("Cannot run ffmpeg") + ":\n" + process.error());

  std::string pending;
  std::vector<std::string> messages;
  int64_t encodedUs = -1;
  auto lastAdvance = std::chrono::steady_clock::now();
  int exitCode = -1;

  for (bool exited = false; !exited;)
  {
    if (canceled())
      return false;

    // Check the exit before reading, to not miss the last output
    exited = process.hasExited(&exitCode);
    pending += process.readError();

    size_t end;
    while ((end = pending.find('\n')) != std::string::npos)
    {
      std::string line = pending.substr(0, end);
      pending.erase(0, end + 1);
      if (!line.empty() && line.back() == '\r')
        line.pop_back();

      const int64_t us = parse_progress(line);
      if (us >= 0)
      {
        if (us > encodedUs)
        {
          encodedUs = us;
          lastAdvance = std::chrono::steady_clock::now();
          progress(0.5 + 0.5 * std::min(1.0, us / (1000.0 * totalMs)));
        }
      }
      // Everything else without the "key=value" form of -progress is a message
      else if (!line.empty() && !is_progress_line(line))
      {
        messages.push_back(line);
        if (messages.size() > 10)
          messages.erase(messages.begin());
      }
    }

    if (!exited)
    {
      if (std::chrono::steady_clock::now() - lastAdvance > kStallTimeout)
        throw std::runtime_error(i18n("ffmpeg stopped responding"));
      std::this_thread::sleep_for(20ms);
    }
  }

  if (exitCode != 0)
  {
    std::string error = i18n("ffmpeg failed to encode the video") + ":";
    for (const auto& message : messages)
      error += "\n" + message;
    throw std::runtime_error(error);
  }

  std::error_code ec;
  fs::rename(partial, output, ec);
  if (ec)
    throw std::runtime_error(i18n("Cannot write the video file") + ":\n" + ec.message());

  progress(1.0);
  return true;
}

} // namespace

bool export_video(const doc::Sprite* sprite, const std::string& ffmpeg, const Options& options,
                  const Callbacks& callbacks)
{
  return encode_video(sprite, ffmpeg, options, callbacks, kMaxVideoFrames);
}

std::optional<Estimate> estimate_size(const doc::Sprite* sprite, const std::string& ffmpeg, const Options& options,
                                      const std::function<bool()>& isCanceled)
{
  const TempDir tempDir;
  const fs::path output = tempDir.path() / (options.format == Format::WEBM ? "estimate.webm" : "estimate.mp4");
  Options sample = options;
  sample.filename = to_utf8(output);

  // Sample less of the big videos, to not fill the temporary folder just for this
  const int scale = resolve_scale({sprite->width(), sprite->height()}, options.scale, options.format);
  const size_t pixels = size_t(sprite->width()) * sprite->height() * scale * scale;
  const size_t maxFrames = std::clamp(kEstimatePixels / pixels, size_t(2), kEstimateFrames);

  double share = 1.0;
  if (!encode_video(sprite, ffmpeg, sample, {{}, isCanceled}, maxFrames, &share))
    return std::nullopt;

  Estimate estimate;
  estimate.exact = (share >= 1.0);
  estimate.bytes = uint64_t(fs::file_size(output) / share);
  return estimate;
}

} // namespace app::video
