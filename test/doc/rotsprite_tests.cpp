// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#include "tests.h"

#include "doc/algorithm/resize_image.h"
#include "doc/algorithm/rotsprite.h"
#include "doc/algorithm/scale2x.h"
#include "doc/image.h"
#include "doc/primitives.h"

#include <memory>

using namespace doc;

TEST(RotSprite, UnrotatedImageIsUnchanged)
{
  // Larger than the 8x scale factor, so uneven downscale sampling would show.
  const std::unique_ptr<Image> src(Image::create(IMAGE_RGB, 24, 24));
  for (int y = 0; y < 24; ++y)
    for (int x = 0; x < 24; ++x)
      put_pixel(src.get(), x, y, rgba(x * 10, y * 10, 0, 255));

  const std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, 24, 24));
  clear_image(dst.get(), 0);
  algorithm::rotsprite_image(dst.get(), src.get(), nullptr, 0, 0, 24, 0, 24, 24, 0, 24);

  EXPECT_EQ(0, count_diff_between_images(src.get(), dst.get()));
}

TEST(RotSprite, BoxReachingOutsideTheDestination)
{
  const std::unique_ptr<Image> src(Image::create(IMAGE_RGB, 8, 8));
  clear_image(src.get(), rgba(255, 0, 0, 255));

  const std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, 8, 8));
  clear_image(dst.get(), 0);
  algorithm::rotsprite_image(dst.get(), src.get(), nullptr, 4, -1.5, 9.5, 4, 4, 9.5, -1.5, 4);

  EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(dst.get(), 4, 4));
  EXPECT_EQ(0u, get_pixel(dst.get(), 0, 0));
}

namespace
{

// An asymmetric shape: a diagonal with a tail.
std::unique_ptr<Image> make_shape()
{
  std::unique_ptr<Image> image(Image::create(IMAGE_RGB, 4, 4));
  clear_image(image.get(), 0);
  for (int i = 0; i < 4; ++i)
    put_pixel(image.get(), i, i, rgba(255, 0, 0, 255));
  put_pixel(image.get(), 1, 0, rgba(0, 0, 255, 255));
  return image;
}

std::unique_ptr<Image> scale2x_of(const Image* src, int w, int h)
{
  std::unique_ptr<Image> result(Image::create(src->pixelFormat(), w, h));
  algorithm::resize_scale2x(src, result.get(), 0);
  return result;
}

} // namespace

TEST(RotSprite, EnlargingWithoutRotationIsScale2x)
{
  const auto src = make_shape();
  for (const int size : {6, 8, 12})
  {
    const std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, size, size));
    clear_image(dst.get(), 0);
    algorithm::rotsprite_image(dst.get(), src.get(), nullptr, 0, 0, size, 0, size, size, 0, size, 0);
    EXPECT_EQ(0, count_diff_between_images(scale2x_of(src.get(), size, size).get(), dst.get())) << size;

    const std::unique_ptr<Image> resized(Image::create(IMAGE_RGB, size, size));
    algorithm::resize_image(src.get(), resized.get(), algorithm::RESIZE_METHOD_ROTSPRITE, nullptr, nullptr, 0);
    EXPECT_EQ(0, count_diff_between_images(dst.get(), resized.get())) << size;
  }
}

TEST(RotSprite, EnlargingKeepsFlips)
{
  const auto src = make_shape();
  const auto expected = scale2x_of(src.get(), 8, 8);
  const std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, 8, 8));

  // Flipped horizontally, then vertically.
  clear_image(dst.get(), 0);
  algorithm::rotsprite_image(dst.get(), src.get(), nullptr, 8, 0, 0, 0, 0, 8, 8, 8, 0);
  for (int y = 0; y < 8; ++y)
    for (int x = 0; x < 8; ++x)
      EXPECT_EQ(get_pixel(expected.get(), 7 - x, y), get_pixel(dst.get(), x, y)) << x << "," << y;

  clear_image(dst.get(), 0);
  algorithm::rotsprite_image(dst.get(), src.get(), nullptr, 0, 8, 8, 8, 8, 0, 0, 0, 0);
  for (int y = 0; y < 8; ++y)
    for (int x = 0; x < 8; ++x)
      EXPECT_EQ(get_pixel(expected.get(), x, 7 - y), get_pixel(dst.get(), x, y)) << x << "," << y;
}

TEST(RotSprite, EnlargedSelectionSkipsUnselectedPixels)
{
  const std::unique_ptr<Image> src(Image::create(IMAGE_RGB, 4, 4));
  clear_image(src.get(), rgba(255, 0, 0, 255));
  const std::unique_ptr<Image> mask(Image::create(IMAGE_BITMAP, 4, 4));
  clear_image(mask.get(), 0);
  for (int y = 0; y < 4; ++y)
    for (int x = 0; x < 2; ++x)
      put_pixel(mask.get(), x, y, 1);

  const std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, 8, 8));
  clear_image(dst.get(), 0);
  algorithm::rotsprite_image(dst.get(), src.get(), mask.get(), 0, 0, 8, 0, 8, 8, 0, 8);

  EXPECT_EQ(rgba(255, 0, 0, 255), get_pixel(dst.get(), 1, 4));
  EXPECT_EQ(0u, get_pixel(dst.get(), 4, 4));
}

TEST(RotSprite, EnlargedMaskKeepsSquareCorners)
{
  const std::unique_ptr<Image> src(Image::create(IMAGE_BITMAP, 3, 3));
  clear_image(src.get(), 0);
  put_pixel(src.get(), 1, 1, 1);

  const std::unique_ptr<Image> dst(Image::create(IMAGE_BITMAP, 6, 6));
  clear_image(dst.get(), 0);
  algorithm::rotsprite_image(dst.get(), src.get(), nullptr, 0, 0, 6, 0, 6, 6, 0, 6);

  EXPECT_EQ(1u, get_pixel(dst.get(), 2, 2));
  EXPECT_EQ(1u, get_pixel(dst.get(), 3, 3));
}

TEST(RotSprite, UnselectedPixelsDoNotBleedIntoTheBackground)
{
  // A diagonal (stair-stepped) selection of index 2 on an indexed background.
  const std::unique_ptr<Image> src(Image::create(IMAGE_INDEXED, 6, 6));
  const std::unique_ptr<Image> mask(Image::create(IMAGE_BITMAP, 6, 6));
  clear_image(src.get(), 2);
  for (int y = 0; y < 6; ++y)
    for (int x = 0; x < 6; ++x)
      put_pixel(mask.get(), x, y, x <= y ? 1 : 0);
  src->setMaskColor(-1);

  for (const int size : {12, 18, 24})
  {
    const std::unique_ptr<Image> dst(Image::create(IMAGE_INDEXED, size, size));
    clear_image(dst.get(), 9);
    algorithm::rotsprite_image(dst.get(), src.get(), mask.get(), 0, 0, size, 0, size, size, 0, size);

    for (int y = 0; y < size; ++y)
      for (int x = 0; x < size; ++x)
      {
        const color_t c = get_pixel(dst.get(), x, y);
        EXPECT_TRUE(c == 2 || c == 9) << size << " at " << x << "," << y << ": " << c;
      }
  }
}

TEST(RotSprite, EnlargingSnapsAFractionalOrigin)
{
  const auto src = make_shape();
  const std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, 8, 8));
  clear_image(dst.get(), 0);
  algorithm::rotsprite_image(dst.get(), src.get(), nullptr, 0.25, -0.25, 8.25, -0.25, 8.25, 7.75, 0.25, 7.75, 0);
  EXPECT_EQ(0, count_diff_between_images(scale2x_of(src.get(), 8, 8).get(), dst.get()));
}
