// Document Library
// Aseprite  | Copyright (C) 2001-2016 David Capello
// Besprited | Copyright (C) 2026      Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "doc/algorithm/resize_image.h"

#include "doc/algorithm/hqx_image.h"
#include "doc/algorithm/rotsprite.h"
#include "doc/algorithm/scale2x.h"
#include "doc/algorithm/xbr.h"
#include "doc/image_impl.h"
#include "doc/palette.h"
#include "doc/primitives_fast.h"
#include "doc/rgbmap.h"
#include "gfx/point.h"

namespace doc::algorithm
{

template <typename ImageTraits> void resize_image_nearest(const Image* src, Image* dst)
{
  const double x_ratio = static_cast<double>(src->width()) / static_cast<double>(dst->width());
  const double y_ratio = static_cast<double>(src->height()) / static_cast<double>(dst->height());
  double px, py;

  LockImageBits<ImageTraits> dstBits(dst);
  auto dstIt = dstBits.begin();

  for (int y = 0; y < dst->height(); ++y)
  {
    py = floor(y * y_ratio);
    for (int x = 0; x < dst->width(); ++x, ++dstIt)
    {
      px = floor(x * x_ratio);
      *dstIt = get_pixel_fast<ImageTraits>(src, px, py);
    }
  }
}

void resize_image(const Image* src, Image* dst, ResizeMethod method, const Palette* pal, const RgbMap* rgbmap,
                  color_t maskColor, int scale)
{
  switch (method)
  {

  // TODO optimize this
  case RESIZE_METHOD_NEAREST_NEIGHBOR:
  {
    ASSERT(src->pixelFormat() == dst->pixelFormat());

    switch (src->pixelFormat())
    {
    case IMAGE_RGB:
      resize_image_nearest<RgbTraits>(src, dst);
      break;
    case IMAGE_GRAYSCALE:
      resize_image_nearest<GrayscaleTraits>(src, dst);
      break;
    case IMAGE_INDEXED:
      resize_image_nearest<IndexedTraits>(src, dst);
      break;
    case IMAGE_BITMAP:
      resize_image_nearest<BitmapTraits>(src, dst);
      break;
    }
    break;
  }

  // TODO optimize this
  case RESIZE_METHOD_BILINEAR:
  {
    uint32_t color[4], dst_color = 0;
    double u, v, du, dv;
    int u_floor, u_floor2;
    int v_floor, v_floor2;
    int x, y;

    u = v = 0.0;
    du = (src->width() - 1) * 1.0 / (dst->width() - 1);
    dv = (src->height() - 1) * 1.0 / (dst->height() - 1);
    for (y = 0; y < dst->height(); ++y)
    {
      for (x = 0; x < dst->width(); ++x)
      {
        u_floor = static_cast<int>(floor(u));
        v_floor = static_cast<int>(floor(v));

        if (u_floor > src->width() - 1)
        {
          u_floor = src->width() - 1;
          u_floor2 = src->width() - 1;
        }
        else if (u_floor == src->width() - 1)
          u_floor2 = u_floor;
        else
          u_floor2 = u_floor + 1;

        if (v_floor > src->height() - 1)
        {
          v_floor = src->height() - 1;
          v_floor2 = src->height() - 1;
        }
        else if (v_floor == src->height() - 1)
          v_floor2 = v_floor;
        else
          v_floor2 = v_floor + 1;

        // get the four colors
        color[0] = src->getPixel(u_floor, v_floor);
        color[1] = src->getPixel(u_floor2, v_floor);
        color[2] = src->getPixel(u_floor, v_floor2);
        color[3] = src->getPixel(u_floor2, v_floor2);

        // calculate the interpolated color
        const double u1 = u - u_floor;
        const double v1 = v - v_floor;
        const double u2 = 1 - u1;
        const double v2 = 1 - v1;

        switch (dst->pixelFormat())
        {
        case IMAGE_RGB:
        {
          const int r = static_cast<int>((rgba_getr(color[0]) * u2 + rgba_getr(color[1]) * u1) * v2 +
                                         (rgba_getr(color[2]) * u2 + rgba_getr(color[3]) * u1) * v1);
          const int g = static_cast<int>((rgba_getg(color[0]) * u2 + rgba_getg(color[1]) * u1) * v2 +
                                         (rgba_getg(color[2]) * u2 + rgba_getg(color[3]) * u1) * v1);
          const int b = static_cast<int>((rgba_getb(color[0]) * u2 + rgba_getb(color[1]) * u1) * v2 +
                                         (rgba_getb(color[2]) * u2 + rgba_getb(color[3]) * u1) * v1);
          const int a = static_cast<int>((rgba_geta(color[0]) * u2 + rgba_geta(color[1]) * u1) * v2 +
                                         (rgba_geta(color[2]) * u2 + rgba_geta(color[3]) * u1) * v1);
          dst_color = rgba(r, g, b, a);
          break;
        }
        case IMAGE_GRAYSCALE:
        {
          const int v = static_cast<int>((graya_getv(color[0]) * u2 + graya_getv(color[1]) * u1) * v2 +
                                         (graya_getv(color[2]) * u2 + graya_getv(color[3]) * u1) * v1);
          const int a = static_cast<int>((graya_geta(color[0]) * u2 + graya_geta(color[1]) * u1) * v2 +
                                         (graya_geta(color[2]) * u2 + graya_geta(color[3]) * u1) * v1);
          dst_color = graya(v, a);
          break;
        }
        case IMAGE_INDEXED:
        {
          // Convert index to RGBA values
          for (int i = 0; i < 4; ++i)
          {
            if (color[i] == maskColor)
              color[i] = pal->getEntry(color[i]) & rgba_rgb_mask; // Set alpha = 0
            else
              color[i] = pal->getEntry(color[i]);
          }

          const int r = static_cast<int>((rgba_getr(color[0]) * u2 + rgba_getr(color[1]) * u1) * v2 +
                                         (rgba_getr(color[2]) * u2 + rgba_getr(color[3]) * u1) * v1);
          const int g = static_cast<int>((rgba_getg(color[0]) * u2 + rgba_getg(color[1]) * u1) * v2 +
                                         (rgba_getg(color[2]) * u2 + rgba_getg(color[3]) * u1) * v1);
          const int b = static_cast<int>((rgba_getb(color[0]) * u2 + rgba_getb(color[1]) * u1) * v2 +
                                         (rgba_getb(color[2]) * u2 + rgba_getb(color[3]) * u1) * v1);
          const int a = static_cast<int>((rgba_geta(color[0]) * u2 + rgba_geta(color[1]) * u1) * v2 +
                                         (rgba_geta(color[2]) * u2 + rgba_geta(color[3]) * u1) * v1);
          dst_color = rgbmap->mapColor(r, g, b, a);
          break;
        }
        }

        dst->putPixel(x, y, dst_color);
        u += du;
      }
      u = 0.0;
      v += dv;
    }
    break;
  }

  case RESIZE_METHOD_ROTSPRITE:
  {
    // Without shrinking there is nothing to rotate or sample down, so
    // Scale2x/3x is used directly.
    if (dst->width() >= src->width() && dst->height() >= src->height())
    {
      // Scale2x would cut the corners off rectangular selection masks.
      if (src->pixelFormat() == IMAGE_BITMAP)
        resize_image(src, dst, RESIZE_METHOD_NEAREST_NEIGHBOR, pal, rgbmap, maskColor);
      else
        resize_scale2x(src, dst, maskColor, scale);
    }
    else
    {
      rotsprite_image(dst, src, nullptr, 0, 0, dst->width(), 0, dst->width(), dst->height(), 0, dst->height());
    }
    break;
  }

  case RESIZE_METHOD_HQX:
    resize_hqx(src, dst, pal, rgbmap, maskColor, scale);
    break;

  case RESIZE_METHOD_XBR:
    resize_xbr(src, dst, pal, maskColor);
    break;
  }
}

void fixup_image_transparent_colors(Image* image)
{
  int x, y;

  switch (image->pixelFormat())
  {

  case IMAGE_RGB:
  {
    int r, g, b, count;
    LockImageBits<RgbTraits> bits(image);
    LockImageBits<RgbTraits>::iterator it = bits.begin();

    for (y = 0; y < image->height(); ++y)
    {
      for (x = 0; x < image->width(); ++x, ++it)
      {
        uint32_t c = *it;

        // if this is a completelly-transparent pixel...
        if (rgba_geta(c) == 0)
        {
          count = 0;
          r = g = b = 0;

          const gfx::Rect area = gfx::Rect(x - 1, y - 1, 3, 3).createIntersection(image->bounds());
          LockImageBits<RgbTraits>::iterator it2 = bits.begin_area(area);
          const LockImageBits<RgbTraits>::iterator end2 = bits.end_area(area);

          for (; it2 != end2; ++it2)
          {
            c = *it2;
            if (rgba_geta(c) > 0)
            {
              r += rgba_getr(c);
              g += rgba_getg(c);
              b += rgba_getb(c);
              ++count;
            }
          }

          if (count > 0)
          {
            r /= count;
            g /= count;
            b /= count;
            *it = rgba(r, g, b, 0);
          }
        }
      }
    }
    break;
  }

  case IMAGE_GRAYSCALE:
  {
    int k, count;
    LockImageBits<GrayscaleTraits> bits(image);
    LockImageBits<GrayscaleTraits>::iterator it = bits.begin();

    for (y = 0; y < image->height(); ++y)
    {
      for (x = 0; x < image->width(); ++x, ++it)
      {
        uint16_t c = *it;

        // If this is a completelly-transparent pixel...
        if (graya_geta(c) == 0)
        {
          count = 0;
          k = 0;

          const gfx::Rect area = gfx::Rect(x - 1, y - 1, 3, 3).createIntersection(image->bounds());
          LockImageBits<GrayscaleTraits>::iterator it2 = bits.begin_area(area);
          const LockImageBits<GrayscaleTraits>::iterator end2 = bits.end_area(area);

          for (; it2 != end2; ++it2)
          {
            c = *it2;
            if (graya_geta(c) > 0)
            {
              k += graya_getv(c);
              ++count;
            }
          }

          if (count > 0)
          {
            k /= count;
            *it = graya(k, 0);
          }
        }
      }
    }
    break;
  }
  }
}

} // namespace doc::algorithm
