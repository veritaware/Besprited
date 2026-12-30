// Document Library
// Copyright (C) 2026 Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "tests.h"

#include "doc/algorithm/cleanedge.h"
#include "doc/color.h"
#include "doc/image.h"
#include "doc/primitives.h"

#include <cmath>
#include <memory>
#include <set>
#include <vector>

using namespace doc;

namespace
{

const color_t kRed = rgba(255, 0, 0, 255);
const color_t kBlue = rgba(0, 0, 255, 255);
const color_t kClear = 0;

std::unique_ptr<Image> make_image(PixelFormat format, int w, int h, const std::vector<color_t>& data)
{
  std::unique_ptr<Image> img(Image::create(format, w, h));
  for (int i = 0; i < w * h; ++i)
    img->putPixel(i % w, i / w, data[i]);
  return img;
}

// Rotates 'src' by 'degrees' around its center into a 'dstSize' square image.
std::unique_ptr<Image> rotate(const Image* src, double degrees, int dstSize, const Image* mask = nullptr)
{
  std::unique_ptr<Image> dst(Image::create(src->pixelFormat(), dstSize, dstSize));
  clear_image(dst.get(), src->pixelFormat() == IMAGE_INDEXED ? src->maskColor() : 0);

  const double a = degrees * 3.14159265358979323846 / 180.0;
  const double cs = std::cos(a), sn = std::sin(a);
  const double cx = dstSize / 2.0, cy = dstSize / 2.0;
  const double hw = src->width() / 2.0, hh = src->height() / 2.0;
  auto px = [&](double x, double y)
  { return std::pair<int, int>{int(cx + x * cs - y * sn), int(cy + x * sn + y * cs)}; };
  const auto p1 = px(-hw, -hh), p2 = px(hw, -hh), p3 = px(hw, hh), p4 = px(-hw, hh);
  algorithm::cleanedge_image(dst.get(), src, mask, p1.first, p1.second, p2.first, p2.second, p3.first, p3.second,
                             p4.first, p4.second);
  return dst;
}

} // namespace

TEST(CleanEdge, FlatImageStaysFlat)
{
  auto src = make_image(IMAGE_RGB, 4, 4, std::vector<color_t>(16, kRed));
  auto dst = rotate(src.get(), 30.0, 12);

  int painted = 0;
  for (int y = 0; y < 12; ++y)
  {
    for (int x = 0; x < 12; ++x)
    {
      const color_t c = get_pixel(dst.get(), x, y);
      if (c != kClear)
      {
        EXPECT_EQ(kRed, c);
        ++painted;
      }
    }
  }
  EXPECT_GT(painted, 0);
}

TEST(CleanEdge, NeverCreatesNewColors)
{
  // Diagonal edge between two colors.
  std::vector<color_t> data;
  for (int y = 0; y < 8; ++y)
    for (int x = 0; x < 8; ++x)
      data.push_back(x > y ? kRed : kBlue);
  auto src = make_image(IMAGE_RGB, 8, 8, data);

  for (double angle : {0.0, 17.0, 45.0, 90.0, 123.0, 200.0})
  {
    auto dst = rotate(src.get(), angle, 24);
    for (int y = 0; y < 24; ++y)
    {
      for (int x = 0; x < 24; ++x)
      {
        const color_t c = get_pixel(dst.get(), x, y);
        EXPECT_TRUE(c == kRed || c == kBlue || c == kClear) << "angle " << angle << " at " << x << "," << y;
      }
    }
  }
}

TEST(CleanEdge, IndexedKeepsIndices)
{
  std::vector<color_t> data;
  for (int y = 0; y < 8; ++y)
    for (int x = 0; x < 8; ++x)
      data.push_back(x > y ? 1 : 2);
  auto src = make_image(IMAGE_INDEXED, 8, 8, data);
  src->setMaskColor(0);

  auto dst = rotate(src.get(), 33.0, 24);
  std::set<color_t> seen;
  for (int y = 0; y < 24; ++y)
    for (int x = 0; x < 24; ++x)
      seen.insert(get_pixel(dst.get(), x, y));
  for (color_t c : seen)
    EXPECT_TRUE(c == 0 || c == 1 || c == 2) << "index " << c;
  EXPECT_TRUE(seen.count(1));
  EXPECT_TRUE(seen.count(2));
}

TEST(CleanEdge, MaskLimitsDrawnPixels)
{
  auto src = make_image(IMAGE_RGB, 4, 4, std::vector<color_t>(16, kRed));
  std::unique_ptr<Image> mask(Image::create(IMAGE_BITMAP, 4, 4));
  clear_image(mask.get(), 0);
  put_pixel(mask.get(), 1, 1, 1);

  auto dst = rotate(src.get(), 0.0, 12, mask.get());
  int painted = 0;
  for (int y = 0; y < 12; ++y)
    for (int x = 0; x < 12; ++x)
      painted += get_pixel(dst.get(), x, y) != kClear;
  EXPECT_EQ(1, painted);
}

TEST(CleanEdge, DegenerateParallelogramDrawsNothing)
{
  auto src = make_image(IMAGE_RGB, 4, 4, std::vector<color_t>(16, kRed));
  std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, 8, 8));
  clear_image(dst.get(), 0);
  algorithm::cleanedge_image(dst.get(), src.get(), nullptr, 2, 2, 2, 2, 2, 2, 2, 2);
  EXPECT_EQ(kClear, get_pixel(dst.get(), 2, 2));
}

TEST(CleanEdge, UnrotatedDiagonalIsUnchanged)
{
  std::vector<color_t> data;
  for (int y = 0; y < 8; ++y)
    for (int x = 0; x < 8; ++x)
      data.push_back(x > y ? kRed : kBlue);
  auto src = make_image(IMAGE_RGB, 8, 8, data);

  std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, 8, 8));
  clear_image(dst.get(), 0);
  algorithm::cleanedge_image(dst.get(), src.get(), nullptr, 0, 0, 8, 0, 8, 8, 0, 8);
  EXPECT_EQ(0, count_diff_between_images(src.get(), dst.get()));
}

TEST(CleanEdge, SkipsTransparentColorOnRgb)
{
  const std::unique_ptr<Image> src(Image::create(IMAGE_RGB, 4, 4));
  clear_image(src.get(), rgba(255, 0, 255, 255));
  src->setMaskColor(rgba(255, 0, 255, 255));

  const std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, 4, 4));
  clear_image(dst.get(), rgba(0, 255, 0, 255));
  algorithm::cleanedge_image(dst.get(), src.get(), nullptr, 0, 0, 4, 0, 4, 4, 0, 4);

  EXPECT_EQ(rgba(0, 255, 0, 255), get_pixel(dst.get(), 1, 1));
}
