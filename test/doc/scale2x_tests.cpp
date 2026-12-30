// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#include "tests.h"

#include "doc/algorithm/integer_scaler.h"
#include "doc/algorithm/resize_image.h"
#include "doc/algorithm/scale2x.h"
#include "doc/image.h"
#include "doc/primitives.h"

#include <memory>
#include <string>
#include <vector>

using namespace doc;

namespace
{

using Rows = std::vector<std::string>;

// '.' is transparent (or zero), '#' and 'o' are two opaque colors.
color_t color_of(PixelFormat format, char c)
{
  switch (format)
  {
  case IMAGE_RGB:
    return c == '#' ? rgba(255, 0, 0, 255) : c == 'o' ? rgba(0, 0, 255, 255) : 0;
  case IMAGE_GRAYSCALE:
    return c == '#' ? graya(255, 255) : c == 'o' ? graya(64, 255) : 0;
  case IMAGE_INDEXED:
    return c == '#' ? 1 : c == 'o' ? 2 : 0;
  default:
    return c == '.' ? 0 : 1;
  }
}

std::unique_ptr<Image> make(PixelFormat format, const Rows& rows)
{
  std::unique_ptr<Image> image(Image::create(format, int(rows[0].size()), int(rows.size())));
  for (int y = 0; y < image->height(); ++y)
    for (int x = 0; x < image->width(); ++x)
      put_pixel(image.get(), x, y, color_of(format, rows[y][x]));
  return image;
}

void expect_image(const Image* image, const Rows& rows)
{
  ASSERT_EQ(int(rows[0].size()), image->width());
  ASSERT_EQ(int(rows.size()), image->height());
  for (int y = 0; y < image->height(); ++y)
    for (int x = 0; x < image->width(); ++x)
      EXPECT_EQ(color_of(image->pixelFormat(), rows[y][x]), get_pixel(image, x, y)) << "at " << x << "," << y;
}

std::unique_ptr<Image> resize(const Image* src, int w, int h, color_t maskColor)
{
  std::unique_ptr<Image> dst(Image::create(src->pixelFormat(), w, h));
  algorithm::resize_scale2x(src, dst.get(), maskColor);
  return dst;
}

const PixelFormat kFormats[] = {IMAGE_RGB, IMAGE_GRAYSCALE, IMAGE_INDEXED, IMAGE_BITMAP};

const Rows kDiagonal = {"#..", //
                        ".#.", //
                        "..#"};

} // namespace

TEST(Scale2x, TwiceSize)
{
  for (const PixelFormat format : kFormats)
  {
    const auto src = make(format, kDiagonal);
    const std::unique_ptr<Image> dst(Image::create(format, 6, 6));
    algorithm::scale2x_image(dst.get(), src.get(), 3, 3);

    expect_image(dst.get(), {"##....", //
                             "#.#...", //
                             ".###..", //
                             "..###.", //
                             "...#.#", //
                             "....##"});
  }
}

TEST(Scale2x, ThriceSize)
{
  for (const PixelFormat format : kFormats)
  {
    const auto src = make(format, kDiagonal);
    const std::unique_ptr<Image> dst(Image::create(format, 9, 9));
    algorithm::scale3x_image(dst.get(), src.get(), 3, 3);

    expect_image(dst.get(), {"###......", //
                             "##.#.....", //
                             "#..#.....", //
                             ".#####...", //
                             "...###...", //
                             "...#####.", //
                             ".....#..#", //
                             ".....#.##", //
                             "......###"});
  }
}

TEST(Scale2x, PlansSmallestTotalFactor)
{
  const int factors[] = {2, 3};
  using Plan = std::vector<int>;
  EXPECT_EQ(Plan{}, algorithm::plan_scale_factors(1, factors));
  EXPECT_EQ(Plan{2}, algorithm::plan_scale_factors(2, factors));
  EXPECT_EQ(Plan{3}, algorithm::plan_scale_factors(3, factors));
  EXPECT_EQ((Plan{2, 2}), algorithm::plan_scale_factors(4, factors));
  EXPECT_EQ(2u, algorithm::plan_scale_factors(5, factors).size()); // 2x3
  EXPECT_EQ(3u, algorithm::plan_scale_factors(7, factors).size()); // 2x2x2
  EXPECT_EQ((Plan{3, 3}), algorithm::plan_scale_factors(9, factors));

  const int withFour[] = {2, 3, 4};
  EXPECT_EQ(Plan{4}, algorithm::plan_scale_factors(4, withFour));
}

TEST(Scale2x, ResizeRepeatsPasses)
{
  const auto src = make(IMAGE_RGB, {"#o", "o#"});
  for (const int size : {4, 6, 8, 12})
  {
    const auto dst = resize(src.get(), size, size, 0);
    for (int y = 0; y < size; ++y)
      for (int x = 0; x < size; ++x)
      {
        const color_t c = get_pixel(dst.get(), x, y);
        EXPECT_TRUE(c == 0 || c == color_of(IMAGE_RGB, '#') || c == color_of(IMAGE_RGB, 'o'));
      }
  }
}

TEST(Scale2x, ResizeToInexactAndUnequalSizes)
{
  const auto src = make(IMAGE_RGB, {"##", "##"});

  // The background clamps, so a solid image stays solid.
  const auto dst = resize(src.get(), 5, 3, -1);
  expect_image(dst.get(), {"#####", "#####", "#####"});
}

TEST(Scale2x, TransparentOutsideRoundsCelCorners)
{
  const auto src = make(IMAGE_RGB, {"##", "##"});
  expect_image(resize(src.get(), 4, 4, 0).get(), {".##.", "####", "####", ".##."});
  expect_image(resize(src.get(), 4, 4, -1).get(), {"####", "####", "####", "####"});
}

TEST(Scale2x, IndexedMaskColorIsTheOutside)
{
  const auto src = make(IMAGE_INDEXED, {"##", "##"});
  expect_image(resize(src.get(), 4, 4, 0).get(), {".##.", "####", "####", ".##."});
}

TEST(Scale2x, HiddenColorsOfTransparentPixelsAreIgnored)
{
  const auto src = make(IMAGE_RGB, kDiagonal);
  const auto expected = resize(src.get(), 6, 6, 0);

  for (int y = 0; y < 3; ++y)
    for (int x = 0; x < 3; ++x)
      if (x != y)
        put_pixel(src.get(), x, y, rgba(x * 40, y * 40, 9, 0));

  EXPECT_EQ(0, count_diff_between_images(expected.get(), resize(src.get(), 6, 6, 0).get()));
}

TEST(Scale2x, DownscaleIsNearestNeighbor)
{
  const auto src = make(IMAGE_RGB, {"##oo", "##oo", "oo##", "oo##"});
  expect_image(resize(src.get(), 2, 2, 0).get(), {"#o", "o#"});
}

TEST(Scale2x, VeryUnequalRatiosStayWithinTheSizeLimit)
{
  const std::unique_ptr<Image> src(Image::create(IMAGE_RGB, 16, 4096));
  clear_image(src.get(), rgba(255, 0, 0, 255));
  const auto dst = resize(src.get(), 4096, 16, -1);
  EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(dst.get(), 4095, 15));
}

TEST(Scale2x, GivenScaleOverridesTheImageSizes)
{
  // A 4x4 cel of a sprite resized from 10 to 21 pixels must use 3x, as the sprite does.
  const auto src = make(IMAGE_RGB, {"#...", ".#..", "..#.", "...#"});
  const std::unique_ptr<Image> thrice(Image::create(IMAGE_RGB, 12, 12));
  algorithm::scale3x_image(thrice.get(), src.get(), 4, 4);

  const std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, 12, 12));
  algorithm::resize_image(src.get(), dst.get(), algorithm::RESIZE_METHOD_ROTSPRITE, nullptr, nullptr, -1, 3);
  EXPECT_EQ(0, count_diff_between_images(thrice.get(), dst.get()));
}

TEST(Scale2x, SinglePixelSource)
{
  const auto src = make(IMAGE_RGB, {"#"});
  expect_image(resize(src.get(), 3, 3, -1).get(), {"###", "###", "###"});
}
