// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#include "tests.h"

#include "app/context.h"
#include "app/document.h"
#include "app/file/file.h"
#include "app/file/webp_format.h"
#include "app/file/webp_options.h"
#include "base/fs.h"
#include "doc/doc.h"

#include <webp/demux.h>
#include <webp/encode.h>
#include <webp/mux.h>

#include <cstdio>
#include <memory>
#include <vector>

using namespace app;
using Bytes = std::vector<uint8_t>;

namespace
{

constexpr int kWidth = 9, kHeight = 7;
const std::vector<int> kDurations = {40, 250, 250, 1000};

// Deletes the loaded document when the test ends.
struct Loaded
{
  std::unique_ptr<app::Document> doc;
  Loaded(app::Context& ctx, const char* filename)
    : doc(load_document(&ctx, filename))
  {
  }
  ~Loaded()
  {
    if (doc)
      doc->close();
  }
  Sprite* sprite() const { return doc->sprite(); }
  LayerImage* layer() const { return static_cast<LayerImage*>(sprite()->folder()->getFirstLayer()); }
  color_t pixel(int frame, int x, int y) const { return layer()->cel(frame_t(frame))->image()->getPixel(x, y); }
  WebPOptions* options() const { return dynamic_cast<WebPOptions*>(doc->getFormatOptions().get()); }
};

// Frames 1 and 2 are identical, and they are partly more transparent than the
// first one, keeping the color of the invisible pixels.
color_t frame_color(int f, int x, int y)
{
  if ((f == 1 || f == 2) && x >= 3 && x < 6 && y >= 3)
    return x == 3 ? rgba(10, 20, 30, 0) : rgba(10, 20, 30, 100);
  return rgba(x * 25, y * 30, f == 3 && x == 7 && y == 5 ? 200 : 0, 255);
}

int save_sprite(app::Context& ctx, const char* filename, int nframes, WebPOptions* options = nullptr,
                doc::ColorMode mode = doc::ColorMode::RGB)
{
  std::unique_ptr<doc::Document> doc(ctx.documents().add(kWidth, kHeight, mode, 8));
  Sprite* sprite = doc->sprite();
  LayerImage* layer = static_cast<LayerImage*>(sprite->folder()->getFirstLayer());

  sprite->setTotalFrames(frame_t(nframes));
  for (int f = 0; f < nframes; ++f)
  {
    if (f > 0)
      layer->addCel(std::make_shared<Cel>(frame_t(f), ImageRef(Image::create(sprite->pixelFormat(), kWidth, kHeight))));
    Image* image = layer->cel(frame_t(f))->image();
    for (int y = 0; y < kHeight; ++y)
      for (int x = 0; x < kWidth; ++x)
        image->putPixel(x, y, mode == doc::ColorMode::RGB ? frame_color(f, x, y) : 1);
    sprite->setFrameDuration(frame_t(f), kDurations[f]);
  }

  if (options)
    static_cast<app::Document*>(doc.get())->setFormatOptions(base::SharedPtr<FormatOptions>(options));

  doc->setFilename(filename);
  const int result = save_document(&ctx, doc.get());
  doc->close();
  return result;
}

Bytes read_file(const char* filename)
{
  Bytes data;
  FILE* fp = std::fopen(filename, "rb");
  if (fp)
  {
    for (int c; (c = std::fgetc(fp)) != EOF;)
      data.push_back(uint8_t(c));
    std::fclose(fp);
  }
  return data;
}

void write_file(const char* filename, const uint8_t* data, size_t size)
{
  FILE* fp = std::fopen(filename, "wb");
  ASSERT_NE(nullptr, fp);
  ASSERT_EQ(size, std::fwrite(data, 1, size, fp));
  std::fclose(fp);
}

// A 16x16 animation written by libwebp's own encoder: a square which moves
// over a transparent background, so it uses sub-frames and their blend and
// dispose methods.
void write_libwebp_animation(const char* filename, bool lossless, std::vector<Bytes>& frames)
{
  WebPAnimEncoderOptions options;
  ASSERT_TRUE(WebPAnimEncoderOptionsInit(&options));
  options.anim_params.loop_count = 5;
  std::unique_ptr<WebPAnimEncoder, decltype(&WebPAnimEncoderDelete)> encoder(WebPAnimEncoderNew(16, 16, &options),
                                                                             WebPAnimEncoderDelete);
  WebPConfig config;
  ASSERT_TRUE(WebPConfigInit(&config));
  config.lossless = lossless;
  config.exact = 1;

  for (int f = 0; f < 3; ++f)
  {
    Bytes rgba(16 * 16 * 4, 0);
    for (int y = 4; y < 8; ++y)
    {
      for (int x = f * 4; x < f * 4 + 4; ++x)
      {
        uint8_t* p = &rgba[(y * 16 + x) * 4];
        p[0] = 255;
        p[1] = uint8_t(f * 100);
        p[3] = 255;
      }
    }
    frames.push_back(rgba);

    WebPPicture picture;
    ASSERT_TRUE(WebPPictureInit(&picture));
    picture.use_argb = 1;
    picture.width = picture.height = 16;
    ASSERT_TRUE(WebPPictureImportRGBA(&picture, rgba.data(), 16 * 4));
    EXPECT_TRUE(WebPAnimEncoderAdd(encoder.get(), &picture, f * 70, &config));
    WebPPictureFree(&picture);
  }

  ASSERT_TRUE(WebPAnimEncoderAdd(encoder.get(), nullptr, 3 * 70, nullptr));
  WebPData data;
  WebPDataInit(&data);
  ASSERT_TRUE(WebPAnimEncoderAssemble(encoder.get(), &data));
  write_file(filename, data.bytes, data.size);
  WebPDataClear(&data);
}

} // namespace

TEST(WebPFormat, AnimationRoundTrip)
{
  app::Context ctx;
  const char* filename = "webp_round_trip.webp";
  ASSERT_EQ(0, save_sprite(ctx, filename, 4));
  EXPECT_TRUE(is_animated_webp_file(filename));

  Loaded loaded(ctx, filename);
  ASSERT_NE(nullptr, loaded.doc);
  ASSERT_EQ(frame_t(4), loaded.sprite()->totalFrames());
  ASSERT_EQ(kWidth, loaded.sprite()->width());
  ASSERT_EQ(kHeight, loaded.sprite()->height());
  for (int f = 0; f < 4; ++f)
  {
    EXPECT_EQ(kDurations[f], loaded.sprite()->frameDuration(frame_t(f)));
    for (int y = 0; y < kHeight; ++y)
      for (int x = 0; x < kWidth; ++x)
        ASSERT_EQ(frame_color(f, x, y), loaded.pixel(f, x, y)) << "frame " << f << " at (" << x << "," << y << ")";
  }
  ASSERT_NE(nullptr, loaded.options());
  EXPECT_EQ(0, loaded.options()->plays());
  EXPECT_TRUE(loaded.options()->lossless());
  EXPECT_TRUE(loaded.options()->animated());
}

TEST(WebPFormat, LoopCountAndLossySettingSurvive)
{
  app::Context ctx;
  const char* filename = "webp_lossy.webp";
  auto options = new WebPOptions;
  options->setLossless(false);
  options->setPlays(3);
  ASSERT_EQ(0, save_sprite(ctx, filename, 4, options));

  Loaded loaded(ctx, filename);
  ASSERT_NE(nullptr, loaded.doc);
  EXPECT_EQ(frame_t(4), loaded.sprite()->totalFrames());
  EXPECT_EQ(3, loaded.options()->plays());
  EXPECT_FALSE(loaded.options()->lossless());
}

TEST(WebPFormat, StillImage)
{
  app::Context ctx;
  const char* filename = "webp_still.webp";
  ASSERT_EQ(0, save_sprite(ctx, filename, 1));
  EXPECT_FALSE(is_animated_webp_file(filename));

  Loaded loaded(ctx, filename);
  ASSERT_NE(nullptr, loaded.doc);
  EXPECT_EQ(frame_t(1), loaded.sprite()->totalFrames());
  EXPECT_EQ(frame_color(0, 2, 3), loaded.pixel(0, 2, 3));
}

TEST(WebPFormat, NumberedSequence)
{
  app::Context ctx;
  auto options = new WebPOptions;
  options->setAnimated(false);
  ASSERT_EQ(0, save_sprite(ctx, "webp_sequence1.webp", 2, options));
  EXPECT_TRUE(base::is_file("webp_sequence1.webp"));
  EXPECT_TRUE(base::is_file("webp_sequence2.webp"));
  EXPECT_FALSE(is_animated_webp_file("webp_sequence1.webp"));
  base::delete_file("webp_sequence1.webp");
  base::delete_file("webp_sequence2.webp");
}

TEST(WebPFormat, LoadsLibWebPAnimations)
{
  app::Context ctx;
  for (bool lossless : {true, false})
  {
    const char* filename = "webp_libwebp.webp";
    std::vector<Bytes> frames;
    write_libwebp_animation(filename, lossless, frames);

    Loaded loaded(ctx, filename);
    ASSERT_NE(nullptr, loaded.doc);
    ASSERT_EQ(frame_t(3), loaded.sprite()->totalFrames());
    EXPECT_EQ(5, loaded.options()->plays());
    for (int f = 0; f < 3; ++f)
    {
      EXPECT_EQ(70, loaded.sprite()->frameDuration(frame_t(f)));
      for (int y = 0; y < 16; ++y)
      {
        for (int x = 0; x < 16; ++x)
        {
          const int alpha = frames[f][(y * 16 + x) * 4 + 3];
          ASSERT_EQ(alpha, rgba_geta(loaded.pixel(f, x, y))) << "frame " << f << " at (" << x << "," << y << ")";
          if (lossless && alpha)
            ASSERT_EQ(frames[f][(y * 16 + x) * 4 + 1], rgba_getg(loaded.pixel(f, x, y)));
        }
      }
    }
  }
}

TEST(WebPFormat, OneFrameOnly)
{
  app::Context ctx;
  const char* filename = "webp_one_frame.webp";
  ASSERT_EQ(0, save_sprite(ctx, filename, 4));

  std::unique_ptr<FileOp> fop(
      FileOp::createLoadDocumentOperation(&ctx, filename, FILE_LOAD_SEQUENCE_NONE | FILE_LOAD_ONE_FRAME));
  ASSERT_NE(nullptr, fop);
  fop->operate();
  fop->done();
  std::unique_ptr<app::Document> doc(fop->releaseDocument());
  ASSERT_NE(nullptr, doc);
  EXPECT_EQ(frame_t(1), doc->sprite()->totalFrames());
  doc->close();
}

TEST(WebPFormat, RejectsOversizedCanvas)
{
  app::Context ctx;
  const char* filename = "webp_oversized.webp";
  ASSERT_EQ(0, save_sprite(ctx, filename, 2));

  // RIFF header, "VP8X", chunk size and flags, then the canvas size minus one.
  Bytes data = read_file(filename);
  ASSERT_GT(data.size(), 30u);
  for (int i : {24, 27})
  {
    data[i] = 0x10;
    data[i + 1] = 0x4e; // 20000
    data[i + 2] = 0;
  }
  write_file(filename, data.data(), data.size());

  std::unique_ptr<FileOp> fop(FileOp::createLoadDocumentOperation(&ctx, filename, FILE_LOAD_SEQUENCE_NONE));
  ASSERT_NE(nullptr, fop);
  fop->operate();
  fop->done();
  EXPECT_TRUE(fop->hasError());
  EXPECT_EQ(nullptr, fop->document());
}

TEST(WebPFormat, RejectsTruncatedFile)
{
  app::Context ctx;
  const char* filename = "webp_truncated.webp";
  ASSERT_EQ(0, save_sprite(ctx, filename, 4));
  const Bytes data = read_file(filename);
  write_file(filename, data.data(), data.size() / 2);

  Loaded loaded(ctx, filename);
  EXPECT_EQ(nullptr, loaded.doc);
}

TEST(WebPFormat, IndexedSpriteIsNotSaved)
{
  app::Context ctx;
  EXPECT_NE(0, save_sprite(ctx, "webp_indexed.webp", 2, nullptr, doc::ColorMode::INDEXED));
}
