// Document Library
// Aseprite  | Copyright (C) 2001-2016 David Capello
// Besprited | Copyright (C) 2026      Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "base/base.h"
#include "doc/algorithm/resize_image.h"
#include "doc/algorithm/rotate.h"
#include "doc/algorithm/scale2x.h"
#include "doc/image_impl.h"
#include "doc/primitives.h"
#include "doc/primitives_fast.h"

#include <cmath>
#include <memory>
#include <utility>

namespace doc::algorithm
{

// Copies 'src' into 'dst' enlarged by 'scale', with (srcX, srcY) of 'src' at
// the top-left corner. Pixels outside 'src' are left untouched.
template <typename ImageTraits> static void upscale_tpl(Image* dst, const Image* src, int srcX, int srcY, int scale)
{
  for (int y = 0; y < dst->height(); ++y)
  {
    const int v = srcY + y / scale;
    if (v < 0 || v >= src->height())
      continue;

    for (int x = 0; x < dst->width(); ++x)
    {
      const int u = srcX + x / scale;
      if (u >= 0 && u < src->width())
        put_pixel_fast<ImageTraits>(dst, x, y, get_pixel_fast<ImageTraits>(src, u, v));
    }
  }
}

// The inverse of upscale_tpl(), taking the 'sample' point of each scale x scale block.
template <typename ImageTraits>
static void downscale_tpl(Image* dst, const Image* src, int dstX, int dstY, int scale, const gfx::Point& sample)
{
  for (int y = 0; y < src->height() / scale; ++y)
  {
    const int v = dstY + y;
    if (v < 0 || v >= dst->height())
      continue;

    for (int x = 0; x < src->width() / scale; ++x)
    {
      const int u = dstX + x;
      if (u >= 0 && u < dst->width())
        put_pixel_fast<ImageTraits>(dst, u, v,
                                    get_pixel_fast<ImageTraits>(src, x * scale + sample.x, y * scale + sample.y));
    }
  }
}

static void upscale(Image* dst, const Image* src, int srcX, int srcY, int scale)
{
  switch (dst->pixelFormat())
  {
  case IMAGE_RGB:
    upscale_tpl<RgbTraits>(dst, src, srcX, srcY, scale);
    break;
  case IMAGE_GRAYSCALE:
    upscale_tpl<GrayscaleTraits>(dst, src, srcX, srcY, scale);
    break;
  case IMAGE_INDEXED:
    upscale_tpl<IndexedTraits>(dst, src, srcX, srcY, scale);
    break;
  case IMAGE_BITMAP:
    upscale_tpl<BitmapTraits>(dst, src, srcX, srcY, scale);
    break;
  }
}

static void downscale(Image* dst, const Image* src, int dstX, int dstY, int scale, const gfx::Point& sample)
{
  switch (dst->pixelFormat())
  {
  case IMAGE_RGB:
    downscale_tpl<RgbTraits>(dst, src, dstX, dstY, scale, sample);
    break;
  case IMAGE_GRAYSCALE:
    downscale_tpl<GrayscaleTraits>(dst, src, dstX, dstY, scale, sample);
    break;
  case IMAGE_INDEXED:
    downscale_tpl<IndexedTraits>(dst, src, dstX, dstY, scale, sample);
    break;
  case IMAGE_BITMAP:
    downscale_tpl<BitmapTraits>(dst, src, dstX, dstY, scale, sample);
    break;
  }
}

// The box to rotate into, relative to the first whole pixel it touches.
struct Box
{
  double x1, y1;     // Top-left corner
  double ux, uy;     // Top edge
  double vx, vy;     // Left edge
  int width, height; // Whole pixels touched
};

// Whether to search for a sample point. Unrotated boxes keep the center, so that
// resizing treats every cel of a sprite and its mask alike, and so do shrunk
// ones, where the search would favor skipping thin details altogether.
static bool wants_sample_search(const Box& box, const Image* src)
{
  const bool rotated = (std::fabs(box.uy) > 1e-3 || std::fabs(box.vx) > 1e-3);
  return rotated && std::hypot(box.ux, box.uy) > src->width() - 1e-3 &&
         std::hypot(box.vx, box.vy) > src->height() - 1e-3;
}

// Picks the point of each scale x scale block to keep: the one that falls least
// often on a color boundary of 'image' (already enlarged), so that thin details
// come out unbroken. Boundaries with transparency weigh more.
template <typename ImageTraits>
static gfx::Point find_sample_point_tpl(const Image* image, const Box& box, int scale, color_t outside)
{
  const bool opaque = (outside == color_t(-1));
  const auto isTransparent = [outside, opaque](color_t c)
  {
    if constexpr (ImageTraits::pixel_format == IMAGE_RGB)
      return rgba_geta(c) == 0;
    else if constexpr (ImageTraits::pixel_format == IMAGE_GRAYSCALE)
      return graya_geta(c) == 0;
    else if constexpr (ImageTraits::pixel_format == IMAGE_INDEXED)
      return !opaque && c == outside;
    else
      return c == 0;
  };

  const double det = box.ux * box.vy - box.uy * box.vx;
  // Large boxes are only spot-checked, to keep interactive rotation fluid.
  const int stride = 1 + int(std::sqrt(double(box.width) * box.height / 16384.0));

  gfx::Point best(scale / 2, scale / 2);
  int bestScore = -1;
  int bestDistance = 0;

  for (int sy = 0; sy < scale; ++sy)
  {
    for (int sx = 0; sx < scale; ++sx)
    {
      int score = 0;
      for (int y = 0; y < box.height; y += stride)
      {
        for (int x = 0; x < box.width; x += stride)
        {
          const double dx = x + (sx + 0.5) / scale - box.x1;
          const double dy = y + (sy + 0.5) / scale - box.y1;
          const double a = (dx * box.vy - dy * box.vx) / det;
          const double b = (box.ux * dy - box.uy * dx) / det;
          if (a < 0.0 || a >= 1.0 || b < 0.0 || b >= 1.0)
            continue;

          const int u = int(a * image->width());
          const int v = int(b * image->height());
          const color_t c = get_pixel_fast<ImageTraits>(image, u, v);
          const bool transparent = isTransparent(c);

          for (const auto& [nx, ny] : {std::pair{u - 1, v}, {u + 1, v}, {u, v - 1}, {u, v + 1}})
          {
            const bool inside = (nx >= 0 && ny >= 0 && nx < image->width() && ny < image->height());
            if (!inside)
            {
              if (!opaque && !transparent)
                score += 3;
              continue;
            }

            const color_t n = get_pixel_fast<ImageTraits>(image, nx, ny);
            const bool transparentNeighbor = isTransparent(n);
            if (c != n && !(transparent && transparentNeighbor))
              score += (transparent || transparentNeighbor ? 3 : 2);
          }
        }
      }

      // Ties go to the point closest to the center.
      const int distance = std::abs(2 * sx + 1 - scale) + std::abs(2 * sy + 1 - scale);
      if (bestScore < 0 || score < bestScore || (score == bestScore && distance < bestDistance))
      {
        best = gfx::Point(sx, sy);
        bestScore = score;
        bestDistance = distance;
      }
    }
  }
  return best;
}

static gfx::Point find_sample_point(const Image* image, const Box& box, int scale, color_t outside)
{
  switch (image->pixelFormat())
  {
  case IMAGE_RGB:
    return find_sample_point_tpl<RgbTraits>(image, box, scale, outside);
  case IMAGE_GRAYSCALE:
    return find_sample_point_tpl<GrayscaleTraits>(image, box, scale, outside);
  case IMAGE_INDEXED:
    return find_sample_point_tpl<IndexedTraits>(image, box, scale, outside);
  case IMAGE_BITMAP:
    return find_sample_point_tpl<BitmapTraits>(image, box, scale, outside);
  }
  return gfx::Point(scale / 2, scale / 2);
}

// Returns 'src' enlarged 8x with three Scale2x passes, in 'buffer'.
static std::unique_ptr<Image> scale8x(const Image* src, const ImageBufferPtr& buffer, const ImageBufferPtr& tmpBuffer)
{
  std::unique_ptr<Image> tmp(Image::create(src->pixelFormat(), src->width() * 8, src->height() * 8, tmpBuffer));
  std::unique_ptr<Image> result(Image::create(src->pixelFormat(), src->width() * 8, src->height() * 8, buffer));

  const color_t maskColor = src->maskColor();
  tmp->setMaskColor(maskColor);
  result->setMaskColor(maskColor);

  result->clear(maskColor);
  result->copy(src, gfx::Clip(src->bounds()));

  for (int i = 0; i < 3; ++i)
  {
    scale2x_image(tmp.get(), result.get(), src->width() * (1 << i), src->height() * (1 << i));
    result->copy(tmp.get(), gfx::Clip(tmp->bounds()));
  }
  return result;
}

// Gives unselected pixels near the selection the color of a selected neighbor.
// Two rings are as far as repeated Scale2x/3x passes can see.
static void extend_selection(Image* image, const Image* mask)
{
  const std::unique_ptr<Image> filled(Image::createCopy(mask));

  for (int ring = 0; ring < 2; ++ring)
  {
    const std::unique_ptr<Image> previous(Image::createCopy(filled.get()));
    for (int y = 0; y < image->height(); ++y)
    {
      for (int x = 0; x < image->width(); ++x)
      {
        if (get_pixel(previous.get(), x, y))
          continue;

        for (const auto& [dx, dy] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}})
        {
          if (previous->bounds().contains(x + dx, y + dy) && get_pixel(previous.get(), x + dx, y + dy))
          {
            put_pixel(image, x, y, get_pixel(image, x + dx, y + dy));
            put_pixel(filled.get(), x, y, 1);
            break;
          }
        }
      }
    }
  }
}

// Draws an unrotated, not shrunk box without RotSprite's 8x round trip. Returns
// false if the box is of any other kind.
static bool enlarge(Image* bmp, const Image* spr, const Image* mask, double x1, double y1, double x2, double y2,
                    double x3, double y3, double x4, double y4, color_t outside)
{
  const auto same = [](double a, double b) { return std::fabs(a - b) < 1e-3; };
  if (!(same(y1, y2) && same(x2, x3) && same(y3, y4) && same(x4, x1)))
    return false;

  const double boxW = x2 - x1;
  const double boxH = y4 - y1;
  const int w = std::abs(int(std::lround(boxW)));
  const int h = std::abs(int(std::lround(boxH)));
  if (!same(std::fabs(boxW), w) || !same(std::fabs(boxH), h) || w < spr->width() || h < spr->height())
    return false;

  // A fractional origin (left over from moving the pivot) is snapped to pixels.
  x1 = x4 = std::round(x1);
  y1 = y2 = std::round(y1);
  x2 = x3 = x1 + std::round(boxW);
  y3 = y4 = y1 + std::round(boxH);

  // Masks keep their square corners.
  if (spr->pixelFormat() == IMAGE_BITMAP)
  {
    parallelogram(bmp, spr, mask, x1, y1, x2, y2, x3, y3, x4, y4);
    return true;
  }

  const std::unique_ptr<Image> source(Image::createCopy(spr));
  std::unique_ptr<Image> scaledMask;
  if (mask)
  {
    // Unselected pixels must not shape the enlarged selection: they are
    // transparent, except on the background, which has no transparency.
    if (outside == color_t(-1))
    {
      std::unique_ptr<Image> selected(Image::create(IMAGE_BITMAP, spr->width(), spr->height()));
      clear_image(selected.get(), 0);
      for (int y = 0; y < spr->height(); ++y)
        for (int x = 0; x < spr->width(); ++x)
          if (mask->bounds().contains(x, y) && get_pixel(mask, x, y))
            put_pixel(selected.get(), x, y, 1);
      extend_selection(source.get(), selected.get());
    }
    else
    {
      const color_t blank = (spr->pixelFormat() == IMAGE_INDEXED ? outside : 0);
      for (int y = 0; y < source->height(); ++y)
        for (int x = 0; x < source->width(); ++x)
          if (!mask->bounds().contains(x, y) || !get_pixel(mask, x, y))
            put_pixel(source.get(), x, y, blank);
    }

    scaledMask.reset(Image::create(IMAGE_BITMAP, w, h));
    clear_image(scaledMask.get(), 0);
    parallelogram(scaledMask.get(), mask, nullptr, 0, 0, w, 0, w, h, 0, h);
  }

  const std::unique_ptr<Image> scaled(Image::create(spr->pixelFormat(), w, h));
  scaled->setMaskColor(spr->maskColor());
  resize_scale2x(source.get(), scaled.get(), outside);

  // 1:1 from here on; this also takes care of flips and blending.
  parallelogram(bmp, scaled.get(), scaledMask.get(), x1, y1, x2, y2, x3, y3, x4, y4);
  return true;
}

void rotsprite_image(Image* bmp, const Image* spr, const Image* mask, double x1, double y1, double x2, double y2,
                     double x3, double y3, double x4, double y4, color_t outside, const Image* guide)
{
  if (enlarge(bmp, spr, mask, x1, y1, x2, y2, x3, y3, x4, y4, outside))
    return;

  static ImageBufferPtr buf[3]; // TODO non-thread safe

  for (int i = 0; i < 3; ++i)
    if (!buf[i])
      buf[i].reset(new ImageBuffer(1));

  const int xmin = int(std::floor(MIN(x1, MIN(x2, MIN(x3, x4)))));
  const int xmax = int(std::ceil(MAX(x1, MAX(x2, MAX(x3, x4)))));
  const int ymin = int(std::floor(MIN(y1, MIN(y2, MIN(y3, y4)))));
  const int ymax = int(std::ceil(MAX(y1, MAX(y2, MAX(y3, y4)))));
  const int rot_width = xmax - xmin;
  const int rot_height = ymax - ymin;

  // A flat box covers no pixel.
  if (rot_width == 0 || rot_height == 0 || (x2 - x1) * (y4 - y1) == (y2 - y1) * (x4 - x1))
    return;

  const int scale = 8;
  const Box box{x1 - xmin, y1 - ymin, x2 - x1, y2 - y1, x4 - x1, y4 - y1, rot_width, rot_height};

  const bool search = wants_sample_search(box, spr);
  gfx::Point sample(scale / 2, scale / 2);

  // The guide goes first, as it borrows the buffers used below.
  if (search && guide)
    sample = find_sample_point(scale8x(guide, buf[2], buf[1]).get(), box, scale, outside);

  const std::unique_ptr<Image> spr_copy(scale8x(spr, buf[2], buf[1]));
  if (search && !guide)
    sample = find_sample_point(spr_copy.get(), box, scale, outside);

  std::unique_ptr<Image> bmp_copy(Image::create(bmp->pixelFormat(), rot_width * scale, rot_height * scale, buf[0]));
  std::unique_ptr<Image> msk_copy;

  const color_t maskColor = spr->maskColor();
  bmp_copy->setMaskColor(maskColor);

  if (mask)
  {
    // Reuses the temporary buffer of scale8x()
    msk_copy.reset(Image::create(IMAGE_BITMAP, mask->width() * scale, mask->height() * scale, buf[1]));
    clear_image(msk_copy.get(), 0);
    upscale(msk_copy.get(), mask, 0, 0, scale);
  }

  clear_image(bmp_copy.get(), maskColor);
  upscale(bmp_copy.get(), bmp, xmin, ymin, scale);

  parallelogram(bmp_copy.get(), spr_copy.get(), msk_copy.get(), (x1 - xmin) * scale, (y1 - ymin) * scale,
                (x2 - xmin) * scale, (y2 - ymin) * scale, (x3 - xmin) * scale, (y3 - ymin) * scale, (x4 - xmin) * scale,
                (y4 - ymin) * scale);

  downscale(bmp, bmp_copy.get(), xmin, ymin, scale, sample);
}

} // namespace doc::algorithm
