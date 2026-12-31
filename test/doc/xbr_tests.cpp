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
#include "fixtures/xbr_expected.h"

#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace doc;

namespace
{

using Rows = std::vector<std::string>;

const Rows kDiagonal = {"#.....", //
                        "##....", //
                        "###...", //
                        "####..", //
                        "#####.", //
                        "######"};

// Same as the input of the reference shaders.
const Rows kFixture = {"wwwwwwww", "wwwrrwww", "wwrwwrww", "wrwwggrw", "brwwgggw", "bbrwwgww", "bbbrrwwk", "bbbbwwkk"};

const color_t kColors[] = {rgba(255, 255, 255, 255), rgba(255, 0, 0, 255), rgba(0, 192, 0, 255), rgba(0, 0, 255, 255),
                           rgba(0, 0, 0, 255)};

int color_index(char c)
{
  return int(std::string("wrgbk").find(c));
}

std::unique_ptr<Image> make(PixelFormat format, const Rows& rows, color_t ink, color_t paper = 0)
{
  std::unique_ptr<Image> image(Image::create(format, int(rows[0].size()), int(rows.size())));
  for (int y = 0; y < image->height(); ++y)
    for (int x = 0; x < image->width(); ++x)
      put_pixel(image.get(), x, y, rows[y][x] == '.' ? paper : ink);
  return image;
}

std::unique_ptr<Image> resize(const Image* src, int w, int h, color_t maskColor, const Palette* palette = nullptr)
{
  std::unique_ptr<Image> dst(Image::create(src->pixelFormat(), w, h));
  algorithm::resize_image(src, dst.get(), algorithm::RESIZE_METHOD_XBR, palette, nullptr, maskColor);
  return dst;
}

std::set<color_t> colors_of(const Image* image)
{
  std::set<color_t> result;
  for (int y = 0; y < image->height(); ++y)
    for (int x = 0; x < image->width(); ++x)
      result.insert(get_pixel(image, x, y));
  return result;
}

} // namespace

TEST(Xbr, BlendMatchesUpstream)
{
  const std::unique_ptr<Image> src(Image::create(IMAGE_RGB, 8, 8));
  for (int y = 0; y < 8; ++y)
    for (int x = 0; x < 8; ++x)
      put_pixel(src.get(), x, y, kColors[color_index(kFixture[y][x])]);

  const uint32_t* expected[] = {kXbrLv22x, kXbrLv23x, kXbrLv24x};
  for (int n = 2; n <= 4; ++n)
  {
    // A background clamps at the edges, as the shaders do.
    const auto dst = resize(src.get(), 8 * n, 8 * n, -1);
    for (int y = 0; y < 8 * n; ++y)
      for (int x = 0; x < 8 * n; ++x)
      {
        const uint32_t rgb = expected[n - 2][y * 8 * n + x];
        const color_t want = rgba(rgb >> 16, (rgb >> 8) & 0xff, rgb & 0xff, 255);
        const color_t got = get_pixel(dst.get(), x, y);
        // Exact halves may round either way on the GPU.
        ASSERT_NEAR(rgba_getr(want), rgba_getr(got), 1) << n << "x at " << x << "," << y;
        ASSERT_NEAR(rgba_getg(want), rgba_getg(got), 1) << n << "x at " << x << "," << y;
        ASSERT_NEAR(rgba_getb(want), rgba_getb(got), 1) << n << "x at " << x << "," << y;
        ASSERT_EQ(255, rgba_geta(got));
      }
  }
}

TEST(Xbr, NoBlendMatchesUpstream)
{
  const auto palette = Palette::create(5);
  const std::unique_ptr<Image> src(Image::create(IMAGE_INDEXED, 8, 8));
  for (int i = 0; i < 5; ++i)
    palette->setEntry(i, kColors[i]);
  for (int y = 0; y < 8; ++y)
    for (int x = 0; x < 8; ++x)
      put_pixel(src.get(), x, y, color_index(kFixture[y][x]));

  const uint32_t* expected[] = {kXbrNoBlend2x, kXbrNoBlend3x, kXbrNoBlend4x};
  for (int n = 2; n <= 4; ++n)
  {
    const auto dst = resize(src.get(), 8 * n, 8 * n, -1, palette.get());
    for (int y = 0; y < 8 * n; ++y)
      for (int x = 0; x < 8 * n; ++x)
      {
        const uint32_t rgb = expected[n - 2][y * 8 * n + x];
        ASSERT_EQ(rgba(rgb >> 16, (rgb >> 8) & 0xff, rgb & 0xff, 255), palette->getEntry(get_pixel(dst.get(), x, y)))
            << n << "x at " << x << "," << y;
      }
  }
}

TEST(Xbr, FlatStaysFlat)
{
  const color_t color = rgba(10, 200, 30, 255);
  const auto src = make(IMAGE_RGB, {"####", "####", "####"}, color);
  const auto dst = resize(src.get(), 17, 11, -1);
  EXPECT_EQ(std::set<color_t>{color}, colors_of(dst.get()));
}

TEST(Xbr, StraightEdgesStaySharp)
{
  const color_t ink = rgba(255, 0, 0, 255), paper = rgba(0, 0, 255, 255);
  const auto vertical = make(IMAGE_RGB, {"##..", "##..", "##..", "##.."}, ink, paper);
  const auto horizontal = make(IMAGE_RGB, {"####", "####", "....", "...."}, ink, paper);
  for (int n = 2; n <= 4; ++n)
  {
    const auto v = resize(vertical.get(), 4 * n, 4 * n, -1);
    const auto h = resize(horizontal.get(), 4 * n, 4 * n, -1);
    for (int y = 0; y < 4 * n; ++y)
      for (int x = 0; x < 4 * n; ++x)
      {
        ASSERT_EQ(x < 2 * n ? ink : paper, get_pixel(v.get(), x, y)) << n;
        ASSERT_EQ(y < 2 * n ? ink : paper, get_pixel(h.get(), x, y)) << n;
      }
  }
}

TEST(Xbr, DiagonalIsSmoothed)
{
  const color_t ink = rgba(0, 0, 0, 255), paper = rgba(255, 255, 255, 255);
  const auto src = make(IMAGE_RGB, kDiagonal, ink, paper);
  const auto dst = resize(src.get(), 24, 24, -1);
  // Nearest-neighbor keeps the corner of the step white.
  EXPECT_NE(paper, get_pixel(dst.get(), 12, 11));
  EXPECT_GT(colors_of(dst.get()).size(), 2u);
}

TEST(Xbr, TransparentBackgroundBlendsAlphaOnly)
{
  // Hidden colors of transparent pixels must not show up.
  const auto src = make(IMAGE_RGB, kDiagonal, rgba(255, 0, 0, 255), rgba(0, 255, 0, 0));
  const auto dst = resize(src.get(), 24, 24, 0);
  bool translucent = false;
  for (const color_t c : colors_of(dst.get()))
  {
    if (rgba_geta(c) == 0)
      continue;
    EXPECT_EQ(rgba(255, 0, 0, 0), c & rgba_rgb_mask);
    translucent |= (rgba_geta(c) < 255);
  }
  EXPECT_TRUE(translucent);
}

TEST(Xbr, Grayscale)
{
  const auto src = make(IMAGE_GRAYSCALE, kDiagonal, graya(0, 255), graya(255, 255));
  const auto dst = resize(src.get(), 24, 24, -1);
  EXPECT_EQ(graya(0, 255), get_pixel(dst.get(), 0, 23));
  EXPECT_EQ(graya(255, 255), get_pixel(dst.get(), 23, 0));
  EXPECT_GT(colors_of(dst.get()).size(), 2u);
}

TEST(Xbr, IndexedKeepsSourceIndices)
{
  const auto palette = Palette::create(8);
  palette->setEntry(3, rgba(255, 0, 0, 255));
  palette->setEntry(5, rgba(255, 0, 0, 255)); // Repeated color
  const auto src = make(IMAGE_INDEXED, kDiagonal, 5);
  for (const int w : {12, 17, 24, 31})
  {
    const auto dst = resize(src.get(), w, 24, 0, palette.get());
    EXPECT_EQ((std::set<color_t>{0, 5}), colors_of(dst.get())) << w;
  }
}

TEST(Xbr, BitmapStaysBinary)
{
  const auto src = make(IMAGE_BITMAP, kDiagonal, 1);
  const auto dst = resize(src.get(), 24, 24, -1);
  EXPECT_EQ((std::set<color_t>{0, 1}), colors_of(dst.get()));
  EXPECT_EQ(1, get_pixel(dst.get(), 12, 11));
}

TEST(Xbr, RectangularSelectionKeepsItsCorners)
{
  const auto src = make(IMAGE_BITMAP, {"....", ".##.", ".##.", "...."}, 1);
  for (const int n : {2, 3, 4, 8})
  {
    const auto dst = resize(src.get(), 4 * n, 4 * n, -1);
    for (int y = 0; y < 4 * n; ++y)
      for (int x = 0; x < 4 * n; ++x)
        ASSERT_EQ(x >= n && x < 3 * n && y >= n && y < 3 * n ? 1 : 0, get_pixel(dst.get(), x, y)) << n;
  }
}

TEST(Xbr, SingleAxisStretchIsNearestNeighbor)
{
  const color_t ink = rgba(255, 0, 0, 255);
  const auto src = make(IMAGE_RGB, {"###", "###", "###"}, ink);
  for (const auto& size : {std::pair(12, 3), std::pair(3, 12), std::pair(12, 2)})
  {
    const auto dst = resize(src.get(), size.first, size.second, 0);
    EXPECT_EQ(std::set<color_t>{ink}, colors_of(dst.get())) << size.first << "x" << size.second;
  }
}

TEST(Xbr, DownscaleIsNearestNeighbor)
{
  const auto src = make(IMAGE_INDEXED, {"##..", "##..", "..##", "..##"}, 3);
  const auto dst = resize(src.get(), 2, 2, 0);
  EXPECT_EQ(3, get_pixel(dst.get(), 0, 0));
  EXPECT_EQ(0, get_pixel(dst.get(), 1, 0));
}
