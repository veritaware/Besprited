// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#include "tests.h"

#include "doc/algorithm/rotsprite.h"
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
