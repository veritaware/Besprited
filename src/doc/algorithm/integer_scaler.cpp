// Document Library
// Copyright (C) 2026 Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "doc/algorithm/integer_scaler.h"

#include "doc/algorithm/resize_image.h"
#include "doc/image.h"
#include "doc/primitives.h"

#include <algorithm>
#include <cstdint>
#include <memory>

namespace doc::algorithm
{

namespace
{

// Largest image the passes may produce (1 GiB of RGBA pixels, without borders).
constexpr int64_t kMaxPixels = int64_t(1) << 28;

// Makes every fully transparent pixel equal, whatever its hidden color is.
color_t normalize(PixelFormat format, color_t c)
{
  if (format == IMAGE_RGB && rgba_geta(c) == 0)
    return 0;
  if (format == IMAGE_GRAYSCALE && graya_geta(c) == 0)
    return 0;
  return c;
}

// Copy of 'src' with a one pixel border, so the pass can see past the edges.
std::unique_ptr<Image> add_border(const Image* src, color_t maskColor)
{
  const int w = src->width();
  const int h = src->height();
  const bool clamp = (maskColor == color_t(-1));
  const color_t outside = (src->pixelFormat() == IMAGE_INDEXED ? maskColor : 0);
  std::unique_ptr<Image> result(Image::create(src->pixelFormat(), w + 2, h + 2));

  for (int y = 0; y < h + 2; ++y)
  {
    for (int x = 0; x < w + 2; ++x)
    {
      color_t c = outside;
      if (clamp || (x > 0 && x <= w && y > 0 && y <= h))
        c = normalize(src->pixelFormat(), get_pixel(src, std::clamp(x - 1, 0, w - 1), std::clamp(y - 1, 0, h - 1)));
      put_pixel(result.get(), x, y, c);
    }
  }
  return result;
}

std::unique_ptr<Image> scale_once(const Image* src, color_t maskColor, int factor, ScalerPass pass)
{
  const std::unique_ptr<Image> bordered = add_border(src, maskColor);
  const std::unique_ptr<Image> scaled(
      Image::create(src->pixelFormat(), bordered->width() * factor, bordered->height() * factor));
  pass(scaled.get(), bordered.get(), factor);

  std::unique_ptr<Image> result(Image::create(src->pixelFormat(), src->width() * factor, src->height() * factor));
  for (int y = 0; y < result->height(); ++y)
    for (int x = 0; x < result->width(); ++x)
      put_pixel(result.get(), x, y, get_pixel(scaled.get(), x + factor, y + factor));
  return result;
}

} // namespace

std::vector<int> plan_scale_factors(int required, std::span<const int> factors)
{
  std::vector<int> best;
  if (required <= 1)
    return best;

  int bestTotal = 0;
  for (const int factor : factors)
  {
    std::vector<int> plan = plan_scale_factors((required + factor - 1) / factor, factors);
    plan.push_back(factor);

    int total = 1;
    for (const int f : plan)
      total *= f;

    if (best.empty() || total < bestTotal || (total == bestTotal && plan.size() < best.size()))
    {
      best = std::move(plan);
      bestTotal = total;
    }
  }
  return best;
}

void resize_with_scaler(const Image* src, Image* dst, color_t maskColor, std::span<const int> factors, ScalerPass pass,
                        int scale)
{
  if (scale < 1)
    scale =
        std::max((dst->width() + src->width() - 1) / src->width(), (dst->height() + src->height() - 1) / src->height());

  std::unique_ptr<Image> scaled;
  int64_t total = 1;
  for (const int factor : plan_scale_factors(scale, factors))
  {
    // Past the limit (e.g. very unequal x/y ratios) nearest-neighbor does the rest.
    total *= factor;
    if (src->width() * total * src->height() * total > kMaxPixels)
      break;

    scaled = scale_once(scaled ? scaled.get() : src, maskColor, factor, pass);
  }

  resize_image(scaled ? scaled.get() : src, dst, RESIZE_METHOD_NEAREST_NEIGHBOR, nullptr, nullptr, maskColor);
}

} // namespace doc::algorithm
