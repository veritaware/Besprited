// Document Library
// Copyright (C) 2026 Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "doc/algorithm/hqx_image.h"

#include "doc/algorithm/integer_scaler.h"
#include "doc/algorithm/resize_image.h"
#include "doc/image.h"
#include "doc/palette.h"
#include "doc/primitives.h"
#include "doc/rgbmap.h"
#include "hqx.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace doc::algorithm
{

namespace
{

// Half of 255, rounded down as the blends are.
constexpr int kHalfAlpha = 127;

// Converts between doc::rgba() (red in the low byte) and hqx's 0xAARRGGBB.
uint32_t swap_red_blue(color_t c)
{
  return rgba(rgba_getb(c), rgba_getg(c), rgba_getr(c), rgba_geta(c));
}

template <bool Binary> void hqx_pass(Image* dst, const Image* src, int factor)
{
  const int w = src->width();
  const int h = src->height();
  std::vector<uint32_t> in(size_t(w) * h);
  std::vector<uint32_t> out(in.size() * factor * factor);

  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x)
      in[size_t(y) * w + x] = swap_red_blue(get_pixel(src, x, y));

  const auto scaler = (factor == 2 ? hq2x_32 : factor == 3 ? hq3x_32 : hq4x_32);
  scaler(in.data(), out.data(), w, h);

  for (int y = 0; y < dst->height(); ++y)
    for (int x = 0; x < dst->width(); ++x)
    {
      color_t c = swap_red_blue(out[size_t(y) * dst->width() + x]);
      // Cut after every pass, or later ones would eat into square corners.
      if (Binary)
        c = (rgba_geta(c) < kHalfAlpha ? 0 : c | rgba_a_mask);
      put_pixel(dst, x, y, c);
    }
}

} // namespace

void resize_hqx(const Image* src, Image* dst, const Palette* palette, const RgbMap* rgbmap, color_t maskColor,
                int scale)
{
  if (scale < 1)
    scale =
        std::max((dst->width() + src->width() - 1) / src->width(), (dst->height() + src->height() - 1) / src->height());

  // Nothing to enlarge, so don't go through RGBA and back.
  if (scale == 1)
  {
    resize_image(src, dst, RESIZE_METHOD_NEAREST_NEIGHBOR, nullptr, nullptr, maskColor);
    return;
  }

  const PixelFormat format = src->pixelFormat();
  const bool clamp = (maskColor == color_t(-1));

  // RGBA color of a palette index, 0 for anything transparent.
  const auto colorOf = [&](color_t index) -> color_t
  {
    if ((!clamp && index == maskColor) || int(index) >= palette->size())
      return 0;
    const color_t c = palette->getEntry(index);
    return rgba_geta(c) != 0 ? c : 0;
  };

  // Palette colors found in the source, to give back the very same indices.
  std::unordered_map<color_t, color_t> indices;
  bool translucent = false;

  const std::unique_ptr<Image> rgb(Image::create(IMAGE_RGB, src->width(), src->height()));
  for (int y = 0; y < src->height(); ++y)
  {
    for (int x = 0; x < src->width(); ++x)
    {
      color_t c = get_pixel(src, x, y);
      switch (format)
      {
      case IMAGE_GRAYSCALE:
        c = rgba(graya_getv(c), graya_getv(c), graya_getv(c), graya_geta(c));
        break;
      case IMAGE_INDEXED:
      {
        const color_t index = c;
        c = colorOf(index);
        if (c != 0)
        {
          indices.emplace(c, index);
          translucent |= (rgba_geta(c) != 255);
        }
        break;
      }
      case IMAGE_BITMAP:
        c = (c ? rgba(255, 255, 255, 255) : 0);
        break;
      default:
        break;
      }
      put_pixel(rgb.get(), x, y, c);
    }
  }

  // Bitmaps and opaque palettes have no colors for soft edges.
  const bool binary = (format == IMAGE_BITMAP || (format == IMAGE_INDEXED && !translucent));

  // Palettes may repeat colors, so the index is taken from around the same place.
  const auto toIndex = [&](color_t c, int x, int y) -> color_t
  {
    const int u = x * src->width() / dst->width();
    const int v = y * src->height() / dst->height();
    const color_t here = get_pixel(src, u, v);
    if (colorOf(here) == c)
      return here;

    if (c == 0 && !clamp)
      return maskColor;

    for (int j = std::max(v - 1, 0); j <= std::min(v + 1, src->height() - 1); ++j)
      for (int i = std::max(u - 1, 0); i <= std::min(u + 1, src->width() - 1); ++i)
        if (colorOf(get_pixel(src, i, j)) == c)
          return get_pixel(src, i, j);

    const auto it = indices.find(c);
    if (it != indices.end())
      return it->second;

    const int r = rgba_getr(c), g = rgba_getg(c), b = rgba_getb(c), a = rgba_geta(c);
    const color_t index = rgbmap->mapColor(r, g, b, a);
    // The map of a sprite with a background may offer the transparent index.
    if (!clamp && index == maskColor)
      return palette->findBestfit(r, g, b, a, maskColor);
    return index;
  };

  const std::unique_ptr<Image> resized(Image::create(IMAGE_RGB, dst->width(), dst->height()));
  static constexpr int kFactors[] = {2, 3, 4};
  resize_with_scaler(rgb.get(), resized.get(), clamp ? maskColor : 0, kFactors,
                     binary ? hqx_pass<true> : hqx_pass<false>, scale);

  for (int y = 0; y < dst->height(); ++y)
  {
    for (int x = 0; x < dst->width(); ++x)
    {
      color_t c = get_pixel(resized.get(), x, y);
      switch (format)
      {
      case IMAGE_GRAYSCALE:
        c = graya(rgba_getr(c), rgba_geta(c));
        break;
      case IMAGE_INDEXED:
        c = toIndex(c, x, y);
        break;
      case IMAGE_BITMAP:
        c = (rgba_geta(c) != 0 ? 1 : 0);
        break;
      default:
        break;
      }
      put_pixel(dst, x, y, c);
    }
  }
}

} // namespace doc::algorithm
