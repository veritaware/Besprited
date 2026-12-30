// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#include "tests.h"

#include "doc/algorithm/resize_image.h"
#include "doc/image.h"
#include "doc/palette.h"
#include "doc/primitives.h"
#include "doc/rgbmap.h"
#include "fixtures/hqx_expected.h"

#include <memory>
#include <string>
#include <vector>

using namespace doc;

namespace
{

using Rows = std::vector<std::string>;

const Rows kShape = {".....", //
                     ".#...", //
                     "..#..", //
                     "...##", //
                     "...##"};

std::unique_ptr<Image> make(PixelFormat format, const Rows& rows, color_t ink, color_t paper = 0)
{
  std::unique_ptr<Image> image(Image::create(format, int(rows[0].size()), int(rows.size())));
  for (int y = 0; y < image->height(); ++y)
    for (int x = 0; x < image->width(); ++x)
      put_pixel(image.get(), x, y, rows[y][x] == '.' ? paper : ink);
  return image;
}

std::unique_ptr<Image> resize(const Image* src, int w, int h, color_t maskColor, const Palette* palette = nullptr,
                              const RgbMap* rgbmap = nullptr)
{
  std::unique_ptr<Image> dst(Image::create(src->pixelFormat(), w, h));
  algorithm::resize_image(src, dst.get(), algorithm::RESIZE_METHOD_HQX, palette, rgbmap, maskColor);
  return dst;
}

} // namespace

TEST(Hqx, MatchesUpstream)
{
  const Rows rows = {"rrwww", "rbbww", "wbrbk", "wwbbk", "kkkkr"};
  const std::unique_ptr<Image> src(Image::create(IMAGE_RGB, 5, 5));
  for (int y = 0; y < 5; ++y)
    for (int x = 0; x < 5; ++x)
    {
      const char c = rows[y][x];
      put_pixel(src.get(), x, y,
                c == 'r'   ? rgba(255, 0, 0, 255)
                : c == 'b' ? rgba(0, 0, 255, 255)
                : c == 'w' ? rgba(255, 255, 255, 255)
                           : rgba(0, 0, 0, 255));
    }

  const uint32_t* expected[] = {kHq2x, kHq3x, kHq4x};
  for (int n = 2; n <= 4; ++n)
  {
    // A background clamps at the edges, as upstream does.
    const auto dst = resize(src.get(), 5 * n, 5 * n, -1);
    for (int y = 0; y < 5 * n; ++y)
      for (int x = 0; x < 5 * n; ++x)
      {
        const uint32_t rgb = expected[n - 2][y * 5 * n + x];
        ASSERT_EQ(rgba((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff, 255), get_pixel(dst.get(), x, y))
            << n << "x at " << x << "," << y;
      }
  }
}

TEST(Hqx, NoFringesAroundTransparentShapes)
{
  // The transparent pixels hide a green that must not show up.
  const auto src = make(IMAGE_RGB, kShape, rgba(200, 100, 50, 255), rgba(0, 255, 0, 0));
  for (const int size : {10, 15, 20, 30, 40})
  {
    const auto dst = resize(src.get(), size, size, 0);
    int soft = 0;
    for (int y = 0; y < size; ++y)
      for (int x = 0; x < size; ++x)
      {
        const color_t c = get_pixel(dst.get(), x, y);
        if (rgba_geta(c) == 0)
          continue;
        soft += (rgba_geta(c) < 255);
        EXPECT_NEAR(200, rgba_getr(c), 1) << size;
        EXPECT_NEAR(100, rgba_getg(c), 1) << size;
        EXPECT_NEAR(50, rgba_getb(c), 1) << size;
      }
    EXPECT_GT(soft, 0) << size;
  }
}

TEST(Hqx, GrayscaleKeepsValueAndAlpha)
{
  const auto src = make(IMAGE_GRAYSCALE, kShape, graya(180, 255), graya(20, 0));
  const auto dst = resize(src.get(), 20, 20, 0);
  EXPECT_EQ(graya(180, 255), get_pixel(dst.get(), 16, 16));
  EXPECT_EQ(0, graya_geta(get_pixel(dst.get(), 19, 0)));
  for (int y = 0; y < 20; ++y)
    for (int x = 0; x < 20; ++x)
      if (graya_geta(get_pixel(dst.get(), x, y)) > 0)
        EXPECT_NEAR(180, graya_getv(get_pixel(dst.get(), x, y)), 1);
}

TEST(Hqx, IndexedKeepsIndicesAndMask)
{
  const auto palette = Palette::create(4);
  palette->setEntry(0, rgba(0, 255, 0, 255));
  palette->setEntry(1, rgba(255, 0, 0, 255));
  palette->setEntry(2, rgba(0, 0, 0, 255));
  palette->setEntry(3, rgba(254, 0, 0, 255)); // Too close to 1 for the RgbMap
  RgbMap rgbmap;
  rgbmap.regenerate(palette.get(), 0);

  for (const color_t ink : {color_t(1), color_t(3)})
  {
    const auto src = make(IMAGE_INDEXED, kShape, ink);
    for (const int size : {10, 15, 20, 40})
    {
      const auto dst = resize(src.get(), size, size, 0, palette.get(), &rgbmap);
      EXPECT_EQ(0, get_pixel(dst.get(), size - 1, 0));
      EXPECT_EQ(ink, get_pixel(dst.get(), size - 2, size - 2));
      for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
        {
          const color_t c = get_pixel(dst.get(), x, y);
          EXPECT_TRUE(c == 0 || c == ink) << c;
        }
    }
  }
}

TEST(Hqx, IndexedKeepsRepeatedColorsApart)
{
  const auto palette = Palette::create(8);
  palette->setEntry(1, rgba(255, 0, 0, 255));
  palette->setEntry(5, rgba(255, 0, 0, 255));
  palette->setEntry(7, rgba(9, 9, 9, 0)); // A second transparent entry
  RgbMap rgbmap;
  rgbmap.regenerate(palette.get(), 0);

  const std::unique_ptr<Image> src(Image::create(IMAGE_INDEXED, 9, 3));
  for (int y = 0; y < 3; ++y)
    for (int x = 0; x < 9; ++x)
      put_pixel(src.get(), x, y, x < 3 ? 1 : x < 6 ? 7 : 5);

  const auto dst = resize(src.get(), 18, 6, 0, palette.get(), &rgbmap);
  EXPECT_EQ(1, get_pixel(dst.get(), 2, 2));
  EXPECT_EQ(7, get_pixel(dst.get(), 8, 2));
  EXPECT_EQ(5, get_pixel(dst.get(), 15, 2));
}

TEST(Hqx, IndexedBlendsNeverBecomeTransparent)
{
  const auto palette = Palette::create(3);
  palette->setEntry(0, rgba(0, 0, 0, 255)); // The transparent color
  palette->setEntry(1, rgba(70, 0, 0, 255));
  palette->setEntry(2, rgba(0, 0, 70, 255));
  RgbMap rgbmap;
  rgbmap.regenerate(palette.get(), -1); // As with a background layer

  const std::unique_ptr<Image> src(Image::create(IMAGE_INDEXED, 4, 4));
  for (int y = 0; y < 4; ++y)
    for (int x = 0; x < 4; ++x)
      put_pixel(src.get(), x, y, x > y ? 1 : 2);

  const auto dst = resize(src.get(), 16, 16, 0, palette.get(), &rgbmap);
  for (int y = 2; y < 14; ++y)
    for (int x = 2; x < 14; ++x)
      EXPECT_NE(0, get_pixel(dst.get(), x, y)) << x << "," << y;
}

TEST(Hqx, BitmapStaysBinary)
{
  const auto src = make(IMAGE_BITMAP, kShape, 1);
  const auto dst = resize(src.get(), 20, 20, -1);
  EXPECT_EQ(0, get_pixel(dst.get(), 19, 0));
  EXPECT_EQ(1, get_pixel(dst.get(), 16, 16));
}

TEST(Hqx, RectangularSelectionKeepsItsCorners)
{
  const auto src = make(IMAGE_BITMAP, {"....", ".##.", ".##.", "...."}, 1);
  for (const int n : {2, 3, 4, 6, 8, 9, 16})
  {
    const auto dst = resize(src.get(), 4 * n, 4 * n, -1);
    EXPECT_EQ(1, get_pixel(dst.get(), n, n)) << n;
    EXPECT_EQ(1, get_pixel(dst.get(), 3 * n - 1, 3 * n - 1)) << n;
  }
}

TEST(Hqx, DownscaleIsNearestNeighbor)
{
  const auto src = make(IMAGE_INDEXED, {"##..", "##..", "..##", "..##"}, 3);
  const auto dst = resize(src.get(), 2, 2, 0);
  EXPECT_EQ(3, get_pixel(dst.get(), 0, 0));
  EXPECT_EQ(0, get_pixel(dst.get(), 1, 0));
}
