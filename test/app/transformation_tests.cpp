// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#include "tests.h"

#include "app/transformation.h"
#include "base/pi.h"
#include "doc/algorithm/rotate.h"
#include "doc/algorithm/shrink_bounds.h"
#include "doc/image.h"
#include "doc/primitives.h"

#include <cmath>
#include <memory>

using namespace app;
using namespace doc;

namespace
{

Transformation makeTransformation(const gfx::RectF& bounds, double angle)
{
  Transformation t(bounds);
  t.angle(angle);
  return t;
}

// Every pixel gets a distinct opaque color so misplaced pixels are detected.
std::unique_ptr<Image> makeNumberedImage(int w, int h)
{
  std::unique_ptr<Image> img(Image::create(IMAGE_RGB, w, h));
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x)
      put_pixel(img.get(), x, y, rgba(x + 1, y + 1, 0, 255));
  return img;
}

// Rotates the image by quarterTurns * 90 degrees counter-clockwise (on screen).
std::unique_ptr<Image> rotateQuarterTurns(const Image* src, int quarterTurns)
{
  const int k = ((quarterTurns % 4) + 4) % 4;
  const int w = src->width(), h = src->height();
  std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, k % 2 ? h : w, k % 2 ? w : h));
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x)
    {
      int u = x, v = y;
      switch (k)
      {
      case 1: u = y; v = w - 1 - x; break;
      case 2: u = w - 1 - x; v = h - 1 - y; break;
      case 3: u = h - 1 - y; v = x; break;
      }
      put_pixel(dst.get(), u, v, get_pixel(src, x, y));
    }
  return dst;
}

// Same steps as PixelsMovement::drawParallelogram() with the FAST algorithm.
std::unique_ptr<Image> applyFastRotation(const Image* src, const Transformation& t)
{
  Transformation::Corners corners;
  t.transformPixelBox(src->size(), corners);
  const gfx::Rect bounds = corners.pixelBounds();
  const gfx::Point lt = bounds.origin();

  std::unique_ptr<Image> dst(Image::create(IMAGE_RGB, bounds.w, bounds.h));
  clear_image(dst.get(), 0);
  const gfx::PointF origin(lt.x, lt.y);
  const gfx::PointF p1 = corners.leftTop() - origin, p2 = corners.rightTop() - origin;
  const gfx::PointF p3 = corners.rightBottom() - origin, p4 = corners.leftBottom() - origin;
  algorithm::parallelogram(dst.get(), src, nullptr, p1.x, p1.y, p2.x, p2.y, p3.x, p3.y, p4.x, p4.y);
  return dst;
}

} // namespace

TEST(Transformation, QuarterTurnsAreDetected)
{
  const gfx::RectF bounds(10, 20, 8, 5);
  const gfx::Size size(8, 5);

  for (int k = -8; k <= 8; ++k)
    EXPECT_TRUE(makeTransformation(bounds, k * PI / 2.0).isUnscaledQuarterTurn(size)) << "k=" << k;

  // As produced by the editor's degrees -> radians snapping.
  EXPECT_TRUE(makeTransformation(bounds, PI * 90.0 / 180.0).isUnscaledQuarterTurn(size));
  EXPECT_TRUE(makeTransformation(bounds, PI * -270.0 / 180.0).isUnscaledQuarterTurn(size));
}

TEST(Transformation, OtherAnglesAreRejected)
{
  const gfx::RectF bounds(0, 0, 8, 5);
  const gfx::Size size(8, 5);

  for (double deg : {1.0, 30.0, 45.0, 89.0, 90.1, 135.0, 179.5, -45.0, -91.0})
    EXPECT_FALSE(makeTransformation(bounds, PI * deg / 180.0).isUnscaledQuarterTurn(size)) << "deg=" << deg;
}

TEST(Transformation, ScaledQuarterTurnsAreRejected)
{
  const gfx::Size size(8, 5);

  EXPECT_FALSE(makeTransformation(gfx::RectF(0, 0, 16, 5), PI / 2.0).isUnscaledQuarterTurn(size));
  EXPECT_FALSE(makeTransformation(gfx::RectF(0, 0, 8, 10), 0.0).isUnscaledQuarterTurn(size));
  // Bounds are pre-rotation, so swapped dimensions are a scale, not a turn.
  EXPECT_FALSE(makeTransformation(gfx::RectF(0, 0, 5, 8), PI / 2.0).isUnscaledQuarterTurn(size));
}

TEST(Transformation, FastAlgorithmIsPixelPerfectOnQuarterTurns)
{
  // Even/odd size combinations exercise integer and half-pixel pivots.
  for (const gfx::Size size : {gfx::Size(4, 4), gfx::Size(5, 5), gfx::Size(6, 4), gfx::Size(7, 3)})
  {
    const auto src = makeNumberedImage(size.w, size.h);

    for (int k = -4; k <= 4; ++k)
    {
      SCOPED_TRACE(testing::Message() << size.w << "x" << size.h << " k=" << k);

      const Transformation t = makeTransformation(gfx::RectF(3, 2, size.w, size.h), k * PI / 2.0);
      ASSERT_TRUE(t.isUnscaledQuarterTurn(src->size()));

      const auto dst = applyFastRotation(src.get(), t);
      gfx::Rect content;
      ASSERT_TRUE(algorithm::shrink_bounds(dst.get(), content, 0));

      const auto expected = rotateQuarterTurns(src.get(), k);
      ASSERT_EQ(expected->size(), content.size());
      for (int y = 0; y < content.h; ++y)
        for (int x = 0; x < content.w; ++x)
          ASSERT_EQ(get_pixel(expected.get(), x, y), get_pixel(dst.get(), content.x + x, content.y + y))
            << "at " << x << "," << y;
    }
  }
}

TEST(Transformation, RotationDoesNotRoundTheAngle)
{
  const gfx::PointF p = Transformation::rotatePoint(gfx::PointF(1000, 0), gfx::PointF(0, 0), PI / 180.0);
  EXPECT_NEAR(1000.0 * std::cos(PI / 180.0), p.x, 1e-9);
  EXPECT_NEAR(-1000.0 * std::sin(PI / 180.0), p.y, 1e-9);
}

TEST(Transformation, MiddlePixelStaysInPlaceOnAnyAngle)
{
  const std::unique_ptr<Image> src(Image::create(IMAGE_RGB, 13, 13));
  clear_image(src.get(), rgba(128, 128, 128, 255));
  const color_t marker = rgba(0, 255, 0, 255);
  put_pixel(src.get(), 6, 6, marker);

  for (int deg = 0; deg < 360; ++deg)
  {
    SCOPED_TRACE(testing::Message() << "deg=" << deg);

    const Transformation t = makeTransformation(gfx::RectF(20, 20, 13, 13), PI * deg / 180.0);
    Transformation::Corners corners;
    t.transformPixelBox(src->size(), corners);

    const auto dst = applyFastRotation(src.get(), t);
    const gfx::Point lt = corners.pixelBounds().origin();
    EXPECT_EQ(marker, get_pixel(dst.get(), 26 - lt.x, 26 - lt.y));
  }
}

TEST(Transformation, QuarterTurnCornersAreNotTruncatedShort)
{
  const Transformation t = makeTransformation(gfx::RectF(20, 20, 2, 20), 3.0 * PI / 2.0);
  Transformation::Corners corners;
  t.transformBox(corners);

  EXPECT_EQ(31, int(corners.leftTop().x));
}

TEST(Transformation, NearQuarterTurnCopiesPixelsOneToOne)
{
  const auto src = makeNumberedImage(100, 100);
  const auto exact = applyFastRotation(src.get(), makeTransformation(gfx::RectF(3, 2, 100, 100), PI / 2.0));
  const auto near = applyFastRotation(src.get(), makeTransformation(gfx::RectF(3, 2, 100, 100), PI / 2.0 + 1e-4));

  ASSERT_EQ(exact->size(), near->size());
  EXPECT_EQ(0, count_diff_between_images(exact.get(), near.get()));
}

TEST(Transformation, FlatBoxIsNotEmpty)
{
  const auto src = makeNumberedImage(10, 4);
  for (double angle : {0.0, PI / 6.0})
  {
    const Transformation t = makeTransformation(gfx::RectF(3, 2, 10, 0), angle);
    Transformation::Corners corners;
    t.transformPixelBox(src->size(), corners);

    EXPECT_FALSE(corners.pixelBounds().isEmpty());
    applyFastRotation(src.get(), t); // Must not crash
  }
}
