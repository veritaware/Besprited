// Document Library
// Copyright (C) 2026 Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.
//
// Port of Hyllian's xBR-lv2 shaders (https://github.com/libretro/glsl-shaders, xbr/shaders):
// xbr-lv2.glsl (commit 235448f2) and xbr-lv2-noblend.glsl (commit cf922e97).
//
// Hyllian's xBR-lv2 Shader
//
// Copyright (C) 2011-2016 Hyllian - sergiogdb@gmail.com
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.
//
// Incorporates some of the ideas from SABR shader. Thanks to Joshua Street.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "doc/algorithm/xbr.h"

#include "doc/algorithm/resize_image.h"
#include "doc/image.h"
#include "doc/palette.h"
#include "doc/primitives.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace doc::algorithm
{

namespace
{

// The shaders' tunable parameters, fixed to their defaults.
constexpr float kLv2Coefficient = 2.0f;
// On the scale of each shader's luma: 0..48 for lv2 and 0..1 for noblend.
constexpr float kBlendEqThreshold = 15.0f;
constexpr float kNoBlendEqThreshold = 0.6f;
constexpr float kBlendLuma[3] = {14.352f, 28.176f, 5.472f};
constexpr float kNoBlendLuma[3] = {0.2126f, 0.7152f, 0.0722f};

enum class Corner
{
  A,
  C
};

// A source pixel: luma and alpha for edge detection, premultiplied RGBA in 0..1
// for blending, and the raw value to write back.
struct Px
{
  float luma = 0, alpha = 0;
  float r = 0, g = 0, b = 0, a = 0;
  color_t raw = 0;
};

float df(const Px& p, const Px& q)
{
  return std::abs(p.luma - q.luma) + std::abs(p.alpha - q.alpha);
}

bool diff(const Px& p, const Px& q)
{
  return p.luma != q.luma || p.alpha != q.alpha;
}

float color_df(const Px& p, const Px& q)
{
  return std::abs(p.r - q.r) + std::abs(p.g - q.g) + std::abs(p.b - q.b) + std::abs(p.a - q.a);
}

class PxImage
{
public:
  PxImage(const Image* img, const Palette* palette, color_t maskColor, const float (&luma)[3])
    : m_w(img->width())
    , m_h(img->height())
    , m_clamp(maskColor == color_t(-1))
    , m_px(static_cast<size_t>(m_w) * m_h)
  {
    if (img->pixelFormat() == IMAGE_INDEXED && !m_clamp)
      m_outside.raw = maskColor;

    // Alpha weighs as much as the whole luma range.
    const float weight = luma[0] + luma[1] + luma[2];

    for (int y = 0; y < m_h; ++y)
    {
      for (int x = 0; x < m_w; ++x)
      {
        const color_t c = get_pixel(img, x, y);
        color_t color = 0;
        switch (img->pixelFormat())
        {
        case IMAGE_RGB:
          color = c;
          break;
        case IMAGE_GRAYSCALE:
          color = rgba(graya_getv(c), graya_getv(c), graya_getv(c), graya_geta(c));
          break;
        case IMAGE_INDEXED:
          if (!m_clamp && c == maskColor)
            break;
          if (!palette)
            color = rgba(c, c, c, 255);
          else if (int(c) < palette->size())
            color = palette->getEntry(c);
          break;
        case IMAGE_BITMAP:
          color = (c ? rgba(255, 255, 255, 255) : 0);
          break;
        }

        Px& p = m_px[static_cast<size_t>(y) * m_w + x];
        p.raw = c;
        p.a = rgba_geta(color) / 255.0f;
        p.r = rgba_getr(color) / 255.0f * p.a;
        p.g = rgba_getg(color) / 255.0f * p.a;
        p.b = rgba_getb(color) / 255.0f * p.a;
        p.luma = p.r * luma[0] + p.g * luma[1] + p.b * luma[2];
        p.alpha = p.a * weight;
      }
    }
  }

  const Px& at(int x, int y) const
  {
    if (m_clamp)
    {
      x = std::clamp(x, 0, m_w - 1);
      y = std::clamp(y, 0, m_h - 1);
    }
    else if (x < 0 || y < 0 || x >= m_w || y >= m_h)
      return m_outside;
    return m_px[static_cast<size_t>(y) * m_w + x];
  }

private:
  int m_w, m_h;
  bool m_clamp;
  std::vector<Px> m_px;
  Px m_outside;
};

// What one of the four corners of the pixel 'e' has to do.
struct Edge
{
  bool edri = false, edr = false, left = false, up = false;
  const Px* color = nullptr; // Neighbor to take the color from
};

// 'turns' rotates the neighborhood: 0 is the bottom-right corner, then
// counterclockwise. Neighbors are named as in the shaders.
Edge detect_edge(const PxImage& img, int x, int y, int turns, Corner corner, float eqThreshold)
{
  const auto n = [&](int dx, int dy) -> const Px&
  {
    for (int t = 0; t < turns; ++t)
    {
      const int tmp = dx;
      dx = dy;
      dy = -tmp;
    }
    return img.at(x + dx, y + dy);
  };

  const Px &e = n(0, 0), &f = n(1, 0), &h = n(0, 1);
  Edge edge;
  if (!diff(e, f) || !diff(e, h))
    return edge;

  const Px &b = n(0, -1), &c = n(1, -1), &d = n(-1, 0), &g = n(-1, 1), &i = n(1, 1);
  const Px &f4 = n(2, 0), &i4 = n(2, 1), &h5 = n(0, 2), &i5 = n(1, 2);
  const auto eq = [&](const Px& p, const Px& q) { return df(p, q) <= eqThreshold; };

  const float wd1 = df(e, c) + df(e, g) + df(i, h5) + df(i, f4) + 4.0f * df(h, f);
  const float wd2 = df(h, d) + df(h, i5) + df(f, i4) + df(f, b) + 4.0f * df(e, i);
  edge.edri = (wd1 <= wd2);
  edge.edr = (wd1 + 0.1f <= wd2);
  if (edge.edr && corner == Corner::C)
    edge.edr = (!eq(f, b) && !eq(f, c)) || (!eq(h, d) && !eq(h, g)) ||
               (eq(e, i) && ((!eq(f, f4) && !eq(f, i4)) || (!eq(h, h5) && !eq(h, i5)))) || eq(e, g) || eq(e, c);
  edge.left = edge.edr && kLv2Coefficient * df(f, g) <= df(h, c) && diff(e, g) && diff(d, g);
  edge.up = edge.edr && kLv2Coefficient * df(h, c) <= df(f, g) && diff(e, c) && diff(b, c);
  edge.color = (df(e, f) <= df(e, h) ? &f : &h);
  return edge;
}

// Lines below which each corner is interpolated, as a*fpy + b*fpx > c.
struct Lines
{
  float a[4], b[4], c[4];
};

constexpr Lines kLine45 = {{1.0f, -1.0f, -1.0f, 1.0f}, {1.0f, 1.0f, -1.0f, -1.0f}, {1.5f, 0.5f, -0.5f, 0.5f}};
constexpr Lines kLine30 = {{1.0f, -1.0f, -1.0f, 1.0f}, {0.5f, 2.0f, -0.5f, -2.0f}, {1.0f, 1.0f, -0.5f, 0.0f}};
constexpr Lines kLine60 = {{1.0f, -1.0f, -1.0f, 1.0f}, {2.0f, 0.5f, -2.0f, -0.5f}, {2.0f, 0.0f, -1.0f, 0.5f}};

float distance(const Lines& line, int k, float fpx, float fpy)
{
  return line.a[k] * fpy + line.b[k] * fpx - line.c[k];
}

Px mix(const Px& p, const Px& q, float t)
{
  Px result = p;
  result.r = p.r + (q.r - p.r) * t;
  result.g = p.g + (q.g - p.g) * t;
  result.b = p.b + (q.b - p.b) * t;
  result.a = p.a + (q.a - p.a) * t;
  return result;
}

int to_byte(float v)
{
  return std::clamp(static_cast<int>(v * 255.0f + 0.5f), 0, 255);
}

// xbr-lv2.glsl. 'stepX' and 'stepY' are the size of a destination pixel in source
// pixels, which sets the width of the antialiasing.
color_t sample_blend(const PxImage& img, PixelFormat format, int x, int y, float fpx, float fpy, float stepX,
                     float stepY)
{
  const Px& e = img.at(x, y);
  float amount[4] = {};
  const Px* color[4] = {&e, &e, &e, &e};

  for (int k = 0; k < 4; ++k)
  {
    const Edge edge = detect_edge(img, x, y, k, Corner::C, kBlendEqThreshold);
    if (!edge.edri && !edge.edr)
      continue;

    // 'width' is in destination pixels. With different ratios each axis counts
    // as much as the line leans on it.
    const auto coverage = [&](const Lines& line, float width, float offset)
    {
      const float a = std::abs(line.a[k]), b = std::abs(line.b[k]);
      const float delta = width * (a * stepY + b * stepX) / (a + b);
      return std::clamp((distance(line, k, fpx, fpy) + delta - offset) / (2.0f * delta), 0.0f, 1.0f);
    };

    float a = 0.0f;
    if (edge.edri)
      a = coverage(kLine45, 1.0f, 0.25f);
    if (edge.edr)
      a = std::max(a, coverage(kLine45, 1.0f, 0.0f));
    if (edge.left)
      a = std::max(a, coverage(kLine30, k % 2 ? 1.0f : 0.5f, 0.0f));
    if (edge.up)
      a = std::max(a, coverage(kLine60, k % 2 ? 0.5f : 1.0f, 0.0f));
    amount[k] = a;
    color[k] = edge.color;
  }

  if (amount[0] == 0.0f && amount[1] == 0.0f && amount[2] == 0.0f && amount[3] == 0.0f)
    return e.raw;

  const Px res1 = mix(mix(e, *color[0], amount[0]), *color[2], amount[2]);
  const Px res2 = mix(mix(e, *color[1], amount[1]), *color[3], amount[3]);
  const Px& res = (color_df(e, res1) <= color_df(e, res2) ? res2 : res1);

  const int a = to_byte(res.a);
  if (a == 0)
    return 0;
  const int r = to_byte(res.r / res.a), g = to_byte(res.g / res.a), b = to_byte(res.b / res.a);
  return (format == IMAGE_GRAYSCALE ? graya(r, a) : rgba(r, g, b, a));
}

// xbr-lv2-noblend.glsl
color_t sample_noblend(const PxImage& img, int x, int y, float fpx, float fpy, Corner corner)
{
  const Px& e = img.at(x, y);
  const Px* color[4] = {nullptr, nullptr, nullptr, nullptr};

  for (int k = 0; k < 4; ++k)
  {
    const Edge edge = detect_edge(img, x, y, k, corner, kNoBlendEqThreshold);
    if (edge.edr && (distance(kLine45, k, fpx, fpy) > 0.0f || (edge.left && distance(kLine30, k, fpx, fpy) > 0.0f) ||
                     (edge.up && distance(kLine60, k, fpx, fpy) > 0.0f)))
      color[k] = edge.color;
  }

  const Px* res1 = color[0] ? color[0] : color[1] ? color[1] : color[2] ? color[2] : &e;
  const Px* res2 = color[3] ? color[3] : color[2] ? color[2] : color[1] ? color[1] : &e;
  return (df(*res1, e) <= df(*res2, e) ? res2 : res1)->raw;
}

} // namespace

void resize_xbr(const Image* src, Image* dst, const Palette* palette, color_t maskColor)
{
  // Stretching a single axis would only blur the ends of shapes.
  if (dst->width() <= src->width() || dst->height() <= src->height())
  {
    resize_image(src, dst, RESIZE_METHOD_NEAREST_NEIGHBOR, nullptr, nullptr, maskColor);
    return;
  }

  const PixelFormat format = src->pixelFormat();
  const bool blend = (format == IMAGE_RGB || format == IMAGE_GRAYSCALE);
  // CORNER_A would round the corners of rectangular selection masks.
  const Corner corner = (format == IMAGE_BITMAP ? Corner::C : Corner::A);
  const PxImage img(src, palette, maskColor, blend ? kBlendLuma : kNoBlendLuma);

  const double xRatio = static_cast<double>(src->width()) / dst->width();
  const double yRatio = static_cast<double>(src->height()) / dst->height();
  for (int y = 0; y < dst->height(); ++y)
  {
    const double sy = (y + 0.5) * yRatio;
    const int iy = static_cast<int>(sy);
    const float fpy = static_cast<float>(sy - iy);

    for (int x = 0; x < dst->width(); ++x)
    {
      const double sx = (x + 0.5) * xRatio;
      const int ix = static_cast<int>(sx);
      const float fpx = static_cast<float>(sx - ix);

      put_pixel(
          dst, x, y,
          blend ? sample_blend(img, format, ix, iy, fpx, fpy, static_cast<float>(xRatio), static_cast<float>(yRatio))
                : sample_noblend(img, ix, iy, fpx, fpy, corner));
    }
  }
}

} // namespace doc::algorithm
