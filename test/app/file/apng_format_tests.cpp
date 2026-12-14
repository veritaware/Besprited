// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#include "tests.h"

#include "app/context.h"
#include "app/document.h"
#include "app/file/apng_decoder.h"
#include "app/file/apng_options.h"
#include "app/file/file.h"
#include "base/fs.h"
#include "doc/doc.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <vector>

#include <zlib.h>

using namespace app;
using Bytes = std::vector<uint8_t>;

namespace
{

constexpr int kWidth = 8, kHeight = 6;
const std::vector<int> kDurations = {40, 250, 1000};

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
};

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

bool contains_chunk(const char* filename, const std::string& type)
{
  const Bytes data = read_file(filename);
  return std::search(data.begin(), data.end(), type.begin(), type.end()) != data.end();
}

// Saves a three-frame sprite, with pixels given by "color", and deletes it.
template <typename Color>
void save_animation(app::Context& ctx, const char* filename, doc::ColorMode mode, Color color,
                    ApngOptions* options = nullptr, bool background = false)
{
  std::unique_ptr<doc::Document> doc(ctx.documents().add(kWidth, kHeight, mode, 8));
  Sprite* sprite = doc->sprite();
  LayerImage* layer = static_cast<LayerImage*>(sprite->folder()->getFirstLayer());
  if (mode == doc::ColorMode::INDEXED)
    for (int i = 0; i < 8; ++i)
      sprite->palette(frame_t(0))->setEntry(i, rgba(i * 30, 255 - i * 30, i, 255));

  sprite->setTotalFrames(frame_t(kDurations.size()));
  for (int f = 0; f < int(kDurations.size()); ++f)
  {
    if (f > 0)
    {
      ImageRef image(Image::create(sprite->pixelFormat(), kWidth, kHeight));
      layer->addCel(std::make_shared<Cel>(frame_t(f), image));
    }
    Image* image = layer->cel(frame_t(f))->image();
    for (int y = 0; y < kHeight; ++y)
      for (int x = 0; x < kWidth; ++x)
        image->putPixel(x, y, color(f, x, y));
    sprite->setFrameDuration(frame_t(f), kDurations[f]);
  }
  if (background)
    layer->configureAsBackground();

  app::Document* appDoc = static_cast<app::Document*>(doc.get());
  if (options)
    appDoc->setFormatOptions(base::SharedPtr<FormatOptions>(options));

  doc->setFilename(filename);
  EXPECT_EQ(0, save_document(&ctx, doc.get()));
  doc->close();
}

template <typename Color> void expect_animation(const Loaded& loaded, Color color)
{
  ASSERT_NE(nullptr, loaded.doc);
  ASSERT_EQ(frame_t(kDurations.size()), loaded.sprite()->totalFrames());
  ASSERT_EQ(kWidth, loaded.sprite()->width());
  ASSERT_EQ(kHeight, loaded.sprite()->height());
  for (int f = 0; f < int(kDurations.size()); ++f)
  {
    EXPECT_EQ(kDurations[f], loaded.sprite()->frameDuration(frame_t(f)));
    for (int y = 0; y < kHeight; ++y)
      for (int x = 0; x < kWidth; ++x)
        ASSERT_EQ(color(f, x, y), loaded.pixel(f, x, y)) << "frame " << f << " at (" << x << "," << y << ")";
  }
}

// The second frame makes some pixels more transparent than the first one.
color_t rgba_color(int f, int x, int y)
{
  if (f == 1 && x < 3 && y < 3)
    return x == 0 ? rgba(0, 0, 0, 0) : rgba(10, 20, 30, 100);
  return rgba(x * 30, y * 40, f == 2 && x == 7 ? 200 : 0, 255);
}

color_t gray_color(int f, int x, int y)
{
  return graya(x * 30 + y, f == x % 3 ? 0x80 : 255);
}

// Index 0 is the transparent color.
color_t indexed_color(int f, int x, int y)
{
  return (x + y + f) % 8;
}

//////////////////////////////////////////////////////////////////////
// Hand-made files, for what our encoder doesn't write

void append32(Bytes& out, uint32_t value)
{
  for (int shift = 24; shift >= 0; shift -= 8)
    out.push_back(uint8_t(value >> shift));
}

void chunk(Bytes& out, const std::string& type, const Bytes& data)
{
  append32(out, uint32_t(data.size()));
  const size_t start = out.size();
  out.insert(out.end(), type.begin(), type.end());
  out.insert(out.end(), data.begin(), data.end());
  append32(out, uint32_t(crc32(0, out.data() + start, uInt(out.size() - start))));
}

struct TestFrame
{
  uint32_t w, x;
  uint8_t dispose, blend;
  uint8_t r, a; // The whole frame has one color
};

// A 4x1 RGBA animation.
Bytes make_apng(const std::vector<TestFrame>& frames, uint32_t declaredFrames, uint32_t sequenceGap = 0)
{
  Bytes out = {137, 80, 78, 71, 13, 10, 26, 10};
  Bytes header;
  append32(header, 4);
  append32(header, 1);
  header.insert(header.end(), {8, 6, 0, 0, 0});
  chunk(out, "IHDR", header);

  Bytes control;
  append32(control, declaredFrames);
  append32(control, 0);
  chunk(out, "acTL", control);

  uint32_t sequence = 0;
  for (size_t i = 0; i < frames.size(); ++i)
  {
    const TestFrame& f = frames[i];
    Bytes fc;
    append32(fc, sequence++);
    append32(fc, f.w);
    append32(fc, 1);
    append32(fc, f.x);
    append32(fc, 0);
    fc.insert(fc.end(), {0, 5, 0, 0, f.dispose, f.blend}); // 5/100 s
    chunk(out, "fcTL", fc);

    Bytes row = {0};
    for (uint32_t x = 0; x < f.w; ++x)
      row.insert(row.end(), {f.r, 0, 0, f.a});
    uLongf size = compressBound(uLong(row.size()));
    Bytes data(size);
    compress(data.data(), &size, row.data(), uLong(row.size()));
    data.resize(size);

    if (i == 0)
      chunk(out, "IDAT", data);
    else
    {
      Bytes fd;
      append32(fd, sequence++ + sequenceGap);
      fd.insert(fd.end(), data.begin(), data.end());
      chunk(out, "fdAT", fd);
    }
  }
  chunk(out, "IEND", {});
  return out;
}

std::vector<std::pair<int, int>> row_of(const ApngImage& image, int frame)
{
  std::vector<std::pair<int, int>> row;
  for (int x = 0; x < image.width; ++x)
    row.emplace_back(image.frames[frame].pixels[x * 4], image.frames[frame].pixels[x * 4 + 3]);
  return row;
}

using Row = std::vector<std::pair<int, int>>;

} // namespace

TEST(ApngFormat, RgbaRoundTripWithDecreasingAlpha)
{
  app::Context ctx;
  save_animation(ctx, "apng_rgba.apng", doc::ColorMode::RGB, rgba_color);
  EXPECT_TRUE(contains_chunk("apng_rgba.apng", "acTL"));

  Loaded loaded(ctx, "apng_rgba.apng");
  expect_animation(loaded, rgba_color);
  EXPECT_FALSE(loaded.layer()->isBackground());
}

TEST(ApngFormat, OpaqueRgbRoundTripsAsBackground)
{
  app::Context ctx;
  auto color = [](int f, int x, int y) { return rgba(x * 20, y * 20, f * 90, 255); };
  save_animation(ctx, "apng_rgb.apng", doc::ColorMode::RGB, color, nullptr, true);

  Loaded loaded(ctx, "apng_rgb.apng");
  expect_animation(loaded, color);
  EXPECT_TRUE(loaded.layer()->isBackground());
}

TEST(ApngFormat, GrayscaleRoundTrip)
{
  app::Context ctx;
  save_animation(ctx, "apng_gray.apng", doc::ColorMode::GRAYSCALE, gray_color);

  Loaded loaded(ctx, "apng_gray.apng");
  expect_animation(loaded, gray_color);
  EXPECT_EQ(IMAGE_GRAYSCALE, loaded.sprite()->pixelFormat());
}

TEST(ApngFormat, IndexedRoundTrip)
{
  app::Context ctx;
  save_animation(ctx, "apng_indexed.apng", doc::ColorMode::INDEXED, indexed_color);

  Loaded loaded(ctx, "apng_indexed.apng");
  expect_animation(loaded, indexed_color);
  EXPECT_EQ(IMAGE_INDEXED, loaded.sprite()->pixelFormat());
  EXPECT_EQ(0u, loaded.sprite()->transparentColor());
  EXPECT_EQ(rgba(210, 45, 7, 255), loaded.sprite()->palette(frame_t(0))->getEntry(7));
}

TEST(ApngFormat, AnimatedPngKeepsTheExtensionAndTheLoopCount)
{
  app::Context ctx;
  save_animation(ctx, "apng_animated.png", doc::ColorMode::RGB, rgba_color, new ApngOptions(3));
  EXPECT_TRUE(contains_chunk("apng_animated.png", "acTL"));

  Loaded loaded(ctx, "apng_animated.png");
  expect_animation(loaded, rgba_color);
  auto options = dynamic_cast<ApngOptions*>(loaded.doc->getFormatOptions().get());
  ASSERT_NE(nullptr, options);
  EXPECT_EQ(3, options->plays());
}

TEST(ApngFormat, PngWithoutOptionsIsStillASequence)
{
  app::Context ctx;
  save_animation(ctx, "apng_sequence.png", doc::ColorMode::RGB, rgba_color);
  EXPECT_TRUE(base::is_file("apng_sequence1.png"));
  EXPECT_TRUE(base::is_file("apng_sequence3.png"));
  EXPECT_FALSE(contains_chunk("apng_sequence1.png", "acTL"));
}

TEST(ApngFormat, NumberedSequenceUsesTheDefaultImages)
{
  app::Context ctx;
  save_animation(ctx, "apng_numbered1.apng", doc::ColorMode::RGB, rgba_color);
  const Bytes data = read_file("apng_numbered1.apng");
  for (const char* filename : {"apng_numbered1.png", "apng_numbered2.png"})
  {
    FILE* fp = std::fopen(filename, "wb");
    ASSERT_NE(nullptr, fp);
    std::fwrite(data.data(), 1, data.size(), fp);
    std::fclose(fp);
  }

  std::unique_ptr<FileOp> fop(FileOp::createLoadDocumentOperation(&ctx, "apng_numbered1.png", FILE_LOAD_SEQUENCE_YES));
  fop->operate();
  fop->done();
  fop->postLoad();
  std::unique_ptr<app::Document> doc(fop->releaseDocument());
  ASSERT_NE(nullptr, doc);
  EXPECT_EQ(frame_t(2), doc->sprite()->totalFrames());
}

TEST(ApngFormat, NumberedAnimationIsNotGroupedIntoASequence)
{
  app::Context ctx;
  save_animation(ctx, "apng_hero1.png", doc::ColorMode::RGB, rgba_color, new ApngOptions);
  save_animation(ctx, "apng_hero2.png", doc::ColorMode::RGB, rgba_color, new ApngOptions);

  std::unique_ptr<FileOp> fop(FileOp::createLoadDocumentOperation(&ctx, "apng_hero1.png", FILE_LOAD_SEQUENCE_ASK));
  fop->operate();
  fop->done();
  fop->postLoad();
  std::unique_ptr<app::Document> doc(fop->releaseDocument());
  ASSERT_NE(nullptr, doc);
  EXPECT_EQ(frame_t(kDurations.size()), doc->sprite()->totalFrames());
}

TEST(ApngFormat, TooLargeAnimationIsNotSaved)
{
  app::Context ctx;
  std::unique_ptr<doc::Document> doc(ctx.documents().add(2048, 2048, doc::ColorMode::RGB));
  doc->sprite()->setTotalFrames(frame_t(65));
  doc->setFilename("apng_too_large.apng");
  EXPECT_EQ(-1, save_document(&ctx, doc.get()));
  EXPECT_FALSE(base::is_file("apng_too_large.apng"));
  doc->close();
}

TEST(ApngFormat, SingleFrameIsAPlainPng)
{
  app::Context ctx;
  std::unique_ptr<doc::Document> doc(ctx.documents().add(3, 2, doc::ColorMode::RGB));
  doc->setFilename("apng_single.apng");
  EXPECT_EQ(0, save_document(&ctx, doc.get()));
  doc->close();
  EXPECT_FALSE(contains_chunk("apng_single.apng", "acTL"));

  Loaded loaded(ctx, "apng_single.apng");
  ASSERT_NE(nullptr, loaded.doc);
  EXPECT_EQ(frame_t(1), loaded.sprite()->totalFrames());
}

TEST(ApngFormat, PaletteChangesAreSavedAsRgba)
{
  app::Context ctx;
  std::unique_ptr<doc::Document> doc(ctx.documents().add(2, 2, doc::ColorMode::INDEXED, 4));
  Sprite* sprite = doc->sprite();
  auto layer = static_cast<LayerImage*>(sprite->folder()->getFirstLayer());
  sprite->setTotalFrames(frame_t(2));
  ImageRef image(Image::create(IMAGE_INDEXED, 2, 2));
  image->clear(1);
  layer->addCel(std::make_shared<Cel>(frame_t(1), image));
  layer->cel(frame_t(0))->image()->clear(1);
  sprite->palette(frame_t(0))->setEntry(1, rgba(255, 0, 0, 255));
  auto palette = sprite->palette(frame_t(0))->clone();
  palette->setEntry(1, rgba(0, 255, 0, 255));
  palette->setFrame(frame_t(1));
  sprite->setPalette(*palette, true);

  doc->setFilename("apng_palettes.apng");
  EXPECT_EQ(0, save_document(&ctx, doc.get()));
  doc->close();

  Loaded loaded(ctx, "apng_palettes.apng");
  ASSERT_NE(nullptr, loaded.doc);
  ASSERT_EQ(IMAGE_RGB, loaded.sprite()->pixelFormat());
  EXPECT_EQ(rgba(255, 0, 0, 255), loaded.pixel(0, 0, 0));
  EXPECT_EQ(rgba(0, 255, 0, 255), loaded.pixel(1, 0, 0));
}

TEST(ApngDecoder, DisposeAndBlendOperations)
{
  const Bytes file = make_apng({{4, 0, 0, 0, 10, 255}, // Base
                                {2, 0, 2, 0, 20, 255}, // Restored to the base afterwards
                                {2, 2, 1, 0, 30, 255}, // Cleared afterwards
                                {4, 0, 0, 1, 90, 0}},  // Fully transparent, blended over
                               4);
  ApngImage image;
  std::string error;
  ASSERT_TRUE(decode_apng(file, false, image, error)) << error;
  EXPECT_EQ("", image.warning);
  ASSERT_EQ(4u, image.frames.size());
  EXPECT_EQ(50, image.frames[0].duration);
  EXPECT_EQ((Row{{20, 255}, {20, 255}, {10, 255}, {10, 255}}), row_of(image, 1));
  EXPECT_EQ((Row{{10, 255}, {10, 255}, {30, 255}, {30, 255}}), row_of(image, 2));
  EXPECT_EQ((Row{{10, 255}, {10, 255}, {0, 0}, {0, 0}}), row_of(image, 3));
}

TEST(ApngDecoder, PreviousOnTheFirstFrameClearsIt)
{
  const Bytes file = make_apng({{4, 0, 2, 0, 10, 255}, {1, 0, 0, 1, 20, 255}}, 2);
  ApngImage image;
  std::string error;
  ASSERT_TRUE(decode_apng(file, false, image, error)) << error;
  ASSERT_EQ(2u, image.frames.size());
  EXPECT_EQ((Row{{20, 255}, {0, 0}, {0, 0}, {0, 0}}), row_of(image, 1));
}

TEST(ApngDecoder, DamagedAnimationGivesTheDefaultImage)
{
  const TestFrame full = {4, 0, 0, 0, 10, 255};
  const std::vector<Bytes> files = {
      make_apng({full, full}, 2, 1),               // Sequence number gap
      make_apng({full, {4, 1, 0, 0, 20, 255}}, 2), // Frame outside the canvas
      make_apng({full, full}, 3),                  // Missing frame
      make_apng({full, full}, 1),                  // Too many frames
      make_apng({full, full}, 0xffffffffu),
  };
  for (size_t i = 0; i < files.size(); ++i)
  {
    ApngImage image;
    std::string error;
    ASSERT_TRUE(decode_apng(files[i], false, image, error)) << i;
    EXPECT_FALSE(image.animated) << i;
    EXPECT_NE("", image.warning) << i;
    ASSERT_EQ(1u, image.frames.size()) << i;
    EXPECT_EQ((Row{{10, 255}, {10, 255}, {10, 255}, {10, 255}}), row_of(image, 0)) << i;
  }
}

TEST(ApngDecoder, CorruptedImageChunkIsNotIgnored)
{
  const TestFrame full = {4, 0, 0, 0, 10, 255};
  Bytes file = make_apng({full, full}, 2);
  const std::string type = "IDAT";
  auto idat = std::search(file.begin(), file.end(), type.begin(), type.end());
  ASSERT_NE(file.end(), idat);
  const size_t length = idat[-1];
  idat[4 + length] ^= 1; // CRC

  ApngImage image;
  std::string error;
  EXPECT_FALSE(decode_apng(file, false, image, error));
}

// Truncated and corrupted files must be rejected or partially loaded.
TEST(ApngDecoder, SurvivesMutatedInput)
{
  const Bytes file = make_apng({{4, 0, 0, 0, 10, 255}, {2, 1, 2, 1, 20, 128}}, 2);
  ApngImage image;
  std::string error;
  for (size_t size = 0; size < file.size(); ++size)
    decode_apng(std::span<const uint8_t>(file.data(), size), false, image, error);
  for (size_t i = 0; i < file.size(); ++i)
  {
    for (uint8_t value : {0x00, 0x01, 0x7f, 0x80, 0xff})
    {
      Bytes mutated = file;
      mutated[i] = value;
      decode_apng(mutated, false, image, error);
    }
  }
}
