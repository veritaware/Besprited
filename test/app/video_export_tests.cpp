// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#include "tests.h"

#include "app/context.h"
#include "app/document.h"
#include "app/video_export.h"
#include "base/fs.h"
#include "doc/doc.h"
#include "she/process.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <thread>

using namespace app;
using namespace doc;
using namespace std::chrono_literals;

namespace
{

bool has(const std::vector<std::string>& args, const std::string& name, const std::string& value)
{
  for (size_t i = 0; i + 1 < args.size(); ++i)
  {
    if (args[i] == name && args[i + 1] == value)
      return true;
  }
  return false;
}

// Runs ffprobe, which reports through stderr with "-o /dev/stderr".
std::string probe(const std::string& ffprobe, const std::string& file)
{
  she::Process process;
  if (!process.start({ffprobe, "-v", "error", "-count_frames", "-show_entries",
                      "stream=width,height,nb_read_frames:format=duration", "-of", "default=noprint_wrappers=1", "-o",
                      "/dev/stderr", file}))
    return {};

  std::string output;
  for (int i = 0; i < 1000; ++i)
  {
    const bool exited = process.hasExited();
    output += process.readError();
    if (exited)
      break;
    std::this_thread::sleep_for(10ms);
  }
  return output;
}

double value_of(const std::string& output, const std::string& key)
{
  const size_t pos = output.find(key + "=");
  return pos == std::string::npos ? -1.0 : std::atof(output.c_str() + pos + key.size() + 1);
}

} // namespace

TEST(VideoExport, ScaleIsAutomaticAndEvenWhereNeeded)
{
  // At least 512 pixels on the short side
  EXPECT_EQ(16, video::resolve_scale({32, 64}, 0, video::Format::MP4));
  EXPECT_EQ(6, video::resolve_scale({100, 100}, 0, video::Format::MP4));
  EXPECT_EQ(2, video::resolve_scale({1920, 1080}, 0, video::Format::WEBM));
  // Long and thin sprites stay under the size limit
  EXPECT_EQ(4, video::resolve_scale({2000, 10}, 0, video::Format::MP4));

  EXPECT_EQ(1, video::resolve_scale({5000, 600}, 1, video::Format::MP4));
  EXPECT_EQ(1, video::resolve_scale({5000, 600}, 0, video::Format::WEBM));
  EXPECT_EQ(2, video::resolve_scale({5001, 600}, 1, video::Format::MP4));
  EXPECT_EQ(4, video::resolve_scale({32, 32}, 3, video::Format::MP4));
  EXPECT_EQ(2, video::resolve_scale({32, 32}, 1, video::Format::MP4));
  EXPECT_EQ(3, video::resolve_scale({32, 32}, 3, video::Format::WEBM));
  EXPECT_EQ(16, video::resolve_scale({32, 32}, 100, video::Format::MP4));
}

TEST(VideoExport, FrameSequenceFollowsAnimationDirection)
{
  EXPECT_EQ((std::vector<frame_t>{1, 2, 3}), video::frame_sequence(1, 3, AniDir::FORWARD));
  EXPECT_EQ((std::vector<frame_t>{3, 2, 1}), video::frame_sequence(1, 3, AniDir::REVERSE));
  EXPECT_EQ((std::vector<frame_t>{1, 2, 3, 2}), video::frame_sequence(1, 3, AniDir::PING_PONG));
  EXPECT_EQ((std::vector<frame_t>{2}), video::frame_sequence(2, 2, AniDir::PING_PONG));
}

TEST(VideoExport, ConcatScriptWithUnevenDurations)
{
  EXPECT_EQ("ffconcat version 1.0\n"
            "file a.png\noption framerate 1000\nduration 0.033\n"
            "file b.png\noption framerate 1000\nduration 1.250\n"
            "file c.png\noption framerate 1000\nduration 0.069\n"
            "file c.png\noption framerate 1000\nduration 0.001\n",
            video::concat_script({{"a.png", 33}, {"b.png", 1250}, {"c.png", 70}}));

  EXPECT_EQ("ffconcat version 1.0\nfile a.png\noption framerate 1000\nduration 0.001\n",
            video::concat_script({{"a.png", 1}}));
}

TEST(VideoExport, Mp4Arguments)
{
  video::Options options;
  options.alpha = true; // Ignored, H.264 has no alpha
  const auto args = video::ffmpeg_arguments("/bin/ffmpeg", "/tmp/list", "-out.mp4", options);

  EXPECT_EQ("/bin/ffmpeg", args.front());
  EXPECT_EQ("file:-out.mp4", args.back());
  EXPECT_TRUE(has(args, "-i", "file:/tmp/list"));
  EXPECT_TRUE(has(args, "-c:v", "libx264"));
  EXPECT_TRUE(has(args, "-crf", "12"));
  EXPECT_TRUE(has(args, "-vf", "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p"));
  EXPECT_TRUE(has(args, "-movflags", "+faststart"));
  EXPECT_TRUE(has(args, "-f", "mp4"));

  options.lossless = true;
  const auto lossless = video::ffmpeg_arguments("ffmpeg", "list", "out.mp4", options);
  EXPECT_TRUE(has(lossless, "-qp", "0"));
  EXPECT_FALSE(has(lossless, "-crf", "12"));
}

TEST(VideoExport, WebmArguments)
{
  video::Options options;
  options.format = video::format_from_filename("Out.WebM");
  options.alpha = true;
  const auto args = video::ffmpeg_arguments("ffmpeg", "list", "out.webm", options);

  EXPECT_TRUE(has(args, "-c:v", "libvpx-vp9"));
  EXPECT_TRUE(has(args, "-crf", "18"));
  EXPECT_TRUE(has(args, "-vf", "scale=out_color_matrix=bt709:out_range=tv,format=yuva420p"));
  EXPECT_TRUE(has(args, "-f", "webm"));

  options.lossless = true;
  EXPECT_TRUE(has(video::ffmpeg_arguments("ffmpeg", "list", "out.webm", options), "-lossless", "1"));
}

TEST(VideoExport, QualityAndBitrate)
{
  EXPECT_EQ(12, video::crf_for_quality(video::kDefaultQuality, video::Format::MP4));
  EXPECT_EQ(18, video::crf_for_quality(video::kDefaultQuality, video::Format::WEBM));
  EXPECT_EQ(1, video::crf_for_quality(100, video::Format::MP4));
  EXPECT_EQ(51, video::crf_for_quality(1, video::Format::MP4));
  EXPECT_EQ(63, video::crf_for_quality(1, video::Format::WEBM));

  video::Options options;
  options.bitrate = 500;
  for (auto format : {video::Format::MP4, video::Format::WEBM})
  {
    options.format = format;
    const auto args = video::ffmpeg_arguments("ffmpeg", "list", "out", options);
    EXPECT_TRUE(has(args, "-b:v", "500k"));
    EXPECT_EQ(args.end(), std::find(args.begin(), args.end(), "-crf"));
  }
}

TEST(VideoExport, CompressionSpeed)
{
  EXPECT_EQ(video::Speed::VERY_SLOW, video::parse_speed("veryslow"));
  EXPECT_FALSE(video::parse_speed("-y").has_value());

  const auto args = [](video::Speed speed, video::Format format)
  {
    video::Options options;
    options.speed = speed;
    options.format = format;
    return video::ffmpeg_arguments("ffmpeg", "list", "out", options);
  };
  const auto cpuUsed = [](const std::vector<std::string>& list)
  { return std::find(list.begin(), list.end(), "-cpu-used") != list.end(); };

  EXPECT_TRUE(has(args(video::Speed::SLOW, video::Format::MP4), "-preset", "slow"));
  EXPECT_TRUE(has(args(video::Speed::VERY_FAST, video::Format::MP4), "-preset", "veryfast"));
  EXPECT_FALSE(cpuUsed(args(video::Speed::SLOW, video::Format::WEBM)));
  EXPECT_TRUE(has(args(video::Speed::VERY_FAST, video::Format::WEBM), "-cpu-used", "5"));
}

TEST(VideoExport, ParseProgress)
{
  EXPECT_EQ(353000, video::parse_progress("out_time_us=353000"));
  EXPECT_EQ(-1, video::parse_progress("out_time_us=N/A"));
  EXPECT_EQ(-1, video::parse_progress("frame=4"));
}

TEST(VideoExport, ExportsWithFfmpegIfAvailable)
{
  const std::string ffmpeg = she::find_executable("ffmpeg");
  const std::string ffprobe = she::find_executable("ffprobe");
  if (ffmpeg.empty() || ffprobe.empty())
    GTEST_SKIP() << "ffmpeg and ffprobe are needed";
#ifdef _WIN32
  GTEST_SKIP() << "needs /dev/stderr";
#endif

  app::Context ctx;
  doc::Document* doc = ctx.documents().add(9, 5, doc::ColorMode::RGB);
  Sprite* sprite = doc->sprite();
  sprite->setTotalFrames(frame_t(3));
  sprite->setFrameDuration(0, 33);
  sprite->setFrameDuration(1, 250);
  sprite->setFrameDuration(2, 70);

  for (const char* name : {"video_export_test.mp4", "video_export_test.webm"})
  {
    video::Options options;
    options.filename = name;
    options.format = video::format_from_filename(name);
    options.scale = 4;
    options.loops = 2;
    options.alpha = true;
    options.toFrame = sprite->lastFrame();

    double lastProgress = 0.0;
    ASSERT_TRUE(video::export_video(sprite, ffmpeg, options, {[&](double value) { lastProgress = value; }, {}}));
    EXPECT_EQ(1.0, lastProgress);
    EXPECT_FALSE(base::is_file(std::string(name) + ".part"));

    const std::string output = probe(ffprobe, name);
    EXPECT_EQ(36, value_of(output, "width")) << output;
    EXPECT_EQ(20, value_of(output, "height")) << output;
    // Six frames plus the 1ms repetition of the last one
    EXPECT_EQ(7, value_of(output, "nb_read_frames")) << output;
    EXPECT_NEAR(0.706, value_of(output, "duration"), 0.002) << output;

    base::delete_file(name);
  }
}

TEST(VideoExport, EstimatesTheBitrateSize)
{
  app::Context ctx;
  doc::Document* doc = ctx.documents().add(8, 8, doc::ColorMode::RGB);
  Sprite* sprite = doc->sprite();
  sprite->setTotalFrames(frame_t(3));
  sprite->setFrameDuration(0, 100);
  sprite->setFrameDuration(1, 200);
  sprite->setFrameDuration(2, 300);

  video::Options options;
  options.toFrame = sprite->lastFrame();
  options.aniDir = AniDir::PING_PONG;
  options.loops = 2;
  options.bitrate = 1000;
  EXPECT_EQ(1600, video::video_duration(sprite, options));
  EXPECT_EQ(200000u, video::estimate_bitrate_size(sprite, options));
}

TEST(VideoExport, CancelAndFailureKeepTheExistingFile)
{
  const std::string ffmpeg = she::find_executable("ffmpeg");
  if (ffmpeg.empty())
    GTEST_SKIP() << "ffmpeg is needed";

  app::Context ctx;
  doc::Document* doc = ctx.documents().add(8, 8, doc::ColorMode::RGB);

  const std::string name = "video_export_keep.mp4";
  std::ofstream(name) << "old";

  video::Options options;
  options.filename = name;
  EXPECT_FALSE(video::export_video(doc->sprite(), ffmpeg, options, {{}, [] { return true; }}));
  EXPECT_EQ(3u, base::file_size(name));

  // Only video files can be overwritten
  video::Options image = options;
  image.filename = "video_export_keep.png";
  EXPECT_THROW(video::export_video(doc->sprite(), ffmpeg, image), std::runtime_error);
  EXPECT_FALSE(base::is_file(image.filename));

  // A program that isn't ffmpeg fails
  EXPECT_THROW(video::export_video(doc->sprite(), BESPRITED_CMAKE_COMMAND, options), std::runtime_error);
  EXPECT_EQ(3u, base::file_size(name));
  EXPECT_FALSE(base::is_file(name + ".part"));

  base::delete_file(name);
}
