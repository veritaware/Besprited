// Document Library
// Aseprite  | Copyright (C) 2001-2016 David Capello
// Besprited | Copyright (C) 2026      Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "doc/algorithm/scale2x.h"

#include "doc/algorithm/integer_scaler.h"
#include "doc/image_impl.h"
#include "doc/primitives_fast.h"

#include <algorithm>

namespace doc::algorithm
{

// More information about EPX/Scale2x:
// http://en.wikipedia.org/wiki/Pixel_art_scaling_algorithms#EPX.2FScale2.C3.97.2FAdvMAME2.C3.97
// http://scale2x.sourceforge.net/algorithm.html
// http://scale2x.sourceforge.net/scale2xandepx.html
template <typename ImageTraits> static void image_scale2x_tpl(Image* dst, const Image* src, int src_w, int src_h)
{
#define A c[0]
#define B c[1]
#define C c[2]
#define D c[3]
#define P c[4]

  LockImageBits<ImageTraits> dstBits(dst, gfx::Rect(0, 0, src_w * 2, src_h * 2));
  auto dstIt = dstBits.begin();
  auto dstIt2 = dstIt;

  color_t c[5];
  for (int y = 0; y < src_h; ++y)
  {
    dstIt2 += src_w * 2;
    for (int x = 0; x < src_w; ++x)
    {
      P = get_pixel_fast<ImageTraits>(src, x, y);
      A = (y > 0 ? get_pixel_fast<ImageTraits>(src, x, y - 1) : P);
      B = (x < src_w - 1 ? get_pixel_fast<ImageTraits>(src, x + 1, y) : P);
      C = (x > 0 ? get_pixel_fast<ImageTraits>(src, x - 1, y) : P);
      D = (y < src_h - 1 ? get_pixel_fast<ImageTraits>(src, x, y + 1) : P);

      *dstIt = (C == A && C != D && A != B ? A : P);
      ++dstIt;
      *dstIt = (A == B && A != C && B != D ? B : P);
      ++dstIt;

      *dstIt2 = (D == C && D != B && C != A ? C : P);
      ++dstIt2;
      *dstIt2 = (B == D && B != A && D != C ? D : P);
      ++dstIt2;
    }
    dstIt += src_w * 2;
  }

#undef A
#undef B
#undef C
#undef D
#undef P
}

// Scale3x, with the source neighborhood named:
//   A B C
//   D E F
//   G H I
template <typename ImageTraits> static void image_scale3x_tpl(Image* dst, const Image* src, int src_w, int src_h)
{
  for (int y = 0; y < src_h; ++y)
  {
    const int up = std::max(y - 1, 0);
    const int down = std::min(y + 1, src_h - 1);

    for (int x = 0; x < src_w; ++x)
    {
      const int left = std::max(x - 1, 0);
      const int right = std::min(x + 1, src_w - 1);

      const color_t A = get_pixel_fast<ImageTraits>(src, left, up);
      const color_t B = get_pixel_fast<ImageTraits>(src, x, up);
      const color_t C = get_pixel_fast<ImageTraits>(src, right, up);
      const color_t D = get_pixel_fast<ImageTraits>(src, left, y);
      const color_t E = get_pixel_fast<ImageTraits>(src, x, y);
      const color_t F = get_pixel_fast<ImageTraits>(src, right, y);
      const color_t G = get_pixel_fast<ImageTraits>(src, left, down);
      const color_t H = get_pixel_fast<ImageTraits>(src, x, down);
      const color_t I = get_pixel_fast<ImageTraits>(src, right, down);

      color_t out[9] = {E, E, E, E, E, E, E, E, E};
      if (B != H && D != F)
      {
        out[0] = (D == B ? D : E);
        out[1] = ((D == B && E != C) || (B == F && E != A) ? B : E);
        out[2] = (B == F ? F : E);
        out[3] = ((D == B && E != G) || (D == H && E != A) ? D : E);
        out[5] = ((B == F && E != I) || (H == F && E != C) ? F : E);
        out[6] = (D == H ? D : E);
        out[7] = ((D == H && E != I) || (H == F && E != G) ? H : E);
        out[8] = (H == F ? F : E);
      }

      for (int i = 0; i < 9; ++i)
        put_pixel_fast<ImageTraits>(dst, x * 3 + i % 3, y * 3 + i / 3, out[i]);
    }
  }
}

void scale2x_image(Image* dst, const Image* src, int src_w, int src_h)
{
  switch (src->pixelFormat())
  {
  case IMAGE_RGB:
    image_scale2x_tpl<RgbTraits>(dst, src, src_w, src_h);
    break;
  case IMAGE_GRAYSCALE:
    image_scale2x_tpl<GrayscaleTraits>(dst, src, src_w, src_h);
    break;
  case IMAGE_INDEXED:
    image_scale2x_tpl<IndexedTraits>(dst, src, src_w, src_h);
    break;
  case IMAGE_BITMAP:
    image_scale2x_tpl<BitmapTraits>(dst, src, src_w, src_h);
    break;
  }
}

void scale3x_image(Image* dst, const Image* src, int src_w, int src_h)
{
  switch (src->pixelFormat())
  {
  case IMAGE_RGB:
    image_scale3x_tpl<RgbTraits>(dst, src, src_w, src_h);
    break;
  case IMAGE_GRAYSCALE:
    image_scale3x_tpl<GrayscaleTraits>(dst, src, src_w, src_h);
    break;
  case IMAGE_INDEXED:
    image_scale3x_tpl<IndexedTraits>(dst, src, src_w, src_h);
    break;
  case IMAGE_BITMAP:
    image_scale3x_tpl<BitmapTraits>(dst, src, src_w, src_h);
    break;
  }
}

static void scale2x_pass(Image* dst, const Image* src, int factor)
{
  if (factor == 2)
    scale2x_image(dst, src, src->width(), src->height());
  else
    scale3x_image(dst, src, src->width(), src->height());
}

void resize_scale2x(const Image* src, Image* dst, color_t maskColor, int scale)
{
  static constexpr int kFactors[] = {2, 3};
  resize_with_scaler(src, dst, maskColor, kFactors, scale2x_pass, scale);
}

} // namespace doc::algorithm
