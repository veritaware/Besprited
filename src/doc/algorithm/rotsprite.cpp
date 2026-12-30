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

// The inverse of upscale_tpl(), taking the center of each scale x scale block.
template <typename ImageTraits> static void downscale_tpl(Image* dst, const Image* src, int dstX, int dstY, int scale)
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
                                    get_pixel_fast<ImageTraits>(src, x * scale + scale / 2, y * scale + scale / 2));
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

static void downscale(Image* dst, const Image* src, int dstX, int dstY, int scale)
{
  switch (dst->pixelFormat())
  {
  case IMAGE_RGB:
    downscale_tpl<RgbTraits>(dst, src, dstX, dstY, scale);
    break;
  case IMAGE_GRAYSCALE:
    downscale_tpl<GrayscaleTraits>(dst, src, dstX, dstY, scale);
    break;
  case IMAGE_INDEXED:
    downscale_tpl<IndexedTraits>(dst, src, dstX, dstY, scale);
    break;
  case IMAGE_BITMAP:
    downscale_tpl<BitmapTraits>(dst, src, dstX, dstY, scale);
    break;
  }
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
                     double x3, double y3, double x4, double y4, color_t outside)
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

  if (rot_width == 0 || rot_height == 0)
    return;

  const int scale = 8;
  std::unique_ptr<Image> bmp_copy(Image::create(bmp->pixelFormat(), rot_width * scale, rot_height * scale, buf[0]));
  std::unique_ptr<Image> tmp_copy(
      Image::create(spr->pixelFormat(), spr->width() * scale, spr->height() * scale, buf[1]));
  std::unique_ptr<Image> spr_copy(
      Image::create(spr->pixelFormat(), spr->width() * scale, spr->height() * scale, buf[2]));
  std::unique_ptr<Image> msk_copy;

  const color_t maskColor = spr->maskColor();

  bmp_copy->setMaskColor(maskColor);
  tmp_copy->setMaskColor(maskColor);
  spr_copy->setMaskColor(maskColor);

  spr_copy->clear(maskColor);
  spr_copy->copy(spr, gfx::Clip(spr->bounds()));

  for (int i = 0; i < 3; ++i)
  {
    // clear_image(tmp_copy, maskColor);
    scale2x_image(tmp_copy.get(), spr_copy.get(), spr->width() * (1 << i), spr->height() * (1 << i));
    spr_copy->copy(tmp_copy.get(), gfx::Clip(tmp_copy->bounds()));
  }

  if (mask)
  {
    // Same ImageBuffer than tmp_copy
    msk_copy.reset(Image::create(IMAGE_BITMAP, mask->width() * scale, mask->height() * scale, buf[1]));
    clear_image(msk_copy.get(), 0);
    upscale(msk_copy.get(), mask, 0, 0, scale);
  }

  clear_image(bmp_copy.get(), maskColor);
  upscale(bmp_copy.get(), bmp, xmin, ymin, scale);

  parallelogram(bmp_copy.get(), spr_copy.get(), msk_copy.get(), (x1 - xmin) * scale, (y1 - ymin) * scale,
                (x2 - xmin) * scale, (y2 - ymin) * scale, (x3 - xmin) * scale, (y3 - ymin) * scale, (x4 - xmin) * scale,
                (y4 - ymin) * scale);

  downscale(bmp, bmp_copy.get(), xmin, ymin, scale);
}

} // namespace doc::algorithm
