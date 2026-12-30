// Document Library
// Copyright (C) 2026 Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.
//
// Port of the CleanEdge shader (https://gist.github.com/torcado194/e2794f5a4b22049ac0a41f972d14c329):
//
// MIT License
// Copyright (c) 2022 torcado
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
// documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
// rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
// permit persons to whom the Software is furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
// Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
// WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
// COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
// OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "doc/algorithm/cleanedge.h"

#include "doc/blend_funcs.h"
#include "doc/color.h"
#include "doc/image_impl.h"
#include "doc/palette.h"
#include "doc/primitives_fast.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace doc::algorithm
{

namespace
{

// The shader's tunable uniforms, fixed to their defaults.
constexpr float kSimilarThreshold = 0.0f;
constexpr float kLineWidth = 1.0f;
constexpr float kHighestColor[3] = {1.0f, 1.0f, 1.0f};
// Cleans up small slope transitions; negligible for rotation, so off.
constexpr bool kCleanup = false;

struct V2
{
  float x, y;
};

V2 operator+(V2 a, V2 b)
{
  return {a.x + b.x, a.y + b.y};
}
V2 operator-(V2 a, V2 b)
{
  return {a.x - b.x, a.y - b.y};
}
V2 operator-(V2 a)
{
  return {-a.x, -a.y};
}
V2 operator*(V2 a, V2 b)
{
  return {a.x * b.x, a.y * b.y};
}

// A source pixel: RGBA in 0..1 for comparisons, plus the raw value to write back.
struct Px
{
  float r = 0, g = 0, b = 0, a = 0;
  color_t raw = 0;
};

float dist4(const Px& p, const Px& q)
{
  const float dr = p.r - q.r, dg = p.g - q.g, db = p.b - q.b, da = p.a - q.a;
  return std::sqrt(dr * dr + dg * dg + db * db + da * da);
}

float dist3(const Px& p, const float (&q)[3])
{
  const float dr = p.r - q[0], dg = p.g - q[1], db = p.b - q[2];
  return std::sqrt(dr * dr + dg * dg + db * db);
}

bool similar(const Px& p, const Px& q)
{
  return (p.a == 0.0f && q.a == 0.0f) || dist4(p, q) <= kSimilarThreshold;
}

bool similar3(const Px& a, const Px& b, const Px& c)
{
  return similar(a, b) && similar(b, c);
}

bool similar4(const Px& a, const Px& b, const Px& c, const Px& d)
{
  return similar(a, b) && similar(b, c) && similar(c, d);
}

bool higher(const Px& p, const Px& q)
{
  if (similar(p, q))
    return false;
  if (p.a == q.a)
    return dist3(p, kHighestColor) < dist3(q, kHighestColor);
  return p.a > q.a;
}

float cd(const Px& a, const Px& b)
{
  return dist4(a, b);
}

float distToLine(V2 testPt, V2 pt1, V2 pt2, V2 dir)
{
  const V2 lineDir = pt2 - pt1;
  const V2 perpDir = {lineDir.y, -lineDir.x};
  const V2 dirToPt1 = pt1 - testPt;
  const float len = std::sqrt(perpDir.x * perpDir.x + perpDir.y * perpDir.y);
  const float side = (perpDir.x * dir.x + perpDir.y * dir.y > 0.0f) ? 1.0f : -1.0f;
  return side * ((perpDir.x * dirToPt1.x + perpDir.y * dirToPt1.y) / len);
}

// Returns the pixel the slice paints at 'point', or nullptr if it doesn't reach it.
// Neighbors are named relative to the quadrant: Up/Down, Forward/Back.
const Px* sliceDist(V2 point, V2 mainDir, V2 pd, const Px& ub, const Px& u, const Px& uf, const Px& uff, const Px& b,
                    const Px& c, const Px& f, const Px& ff, const Px& db, const Px& d, const Px& df, const Px& dff,
                    const Px& ddb, const Px& dd, const Px& ddf)
{
  constexpr float minWidth = 0.45f;
  constexpr float maxWidth = 1.142f;
  const float lw = std::max(minWidth, std::min(maxWidth, kLineWidth));
  point = mainDir * (point - V2{0.5f, 0.5f}) + V2{0.5f, 0.5f};

  // Edge detection
  const float distAgainst = 4.0f * cd(f, d) + cd(uf, c) + cd(c, db) + cd(ff, df) + cd(df, dd);
  const float distTowards = 4.0f * cd(c, df) + cd(u, f) + cd(f, dff) + cd(b, d) + cd(d, ddf);
  bool shouldSlice = (distAgainst < distTowards) || ((distAgainst < distTowards + 0.001f) && !higher(c, f));
  if (similar4(f, d, b, u) && similar4(uf, df, db, ub) && !similar(c, f)) // checkerboard
    shouldSlice = false;
  if (!shouldSlice)
    return nullptr;

  const V2 center = {0.5f, 0.5f};
  const auto at = [&](float x, float y) { return center + V2{x, y} * pd; };
  float dist = 1.0f;
  bool flip = false;

  if (similar3(f, d, db) && !similar3(f, d, b) && !similar(uf, db)) // lower shallow 2:1 slant
  {
    if (similar(c, df) && higher(c, f))
    {
      // single pixel wide diagonal, don't flip
    }
    else
    {
      if (higher(c, f))
        flip = true;
      if (similar(u, f) && !similar(c, df) && !higher(c, u))
        flip = true;
    }

    if (flip)
      dist = lw - distToLine(point, at(1.5f, -1.0f), at(-0.5f, 0.0f), -pd);
    else
      dist = distToLine(point, at(1.5f, 0.0f), at(-0.5f, 1.0f), pd);

    if constexpr (kCleanup)
    {
      if (!flip && similar(c, uf) && !(similar3(c, uf, uff) && !similar3(c, uf, ff) && !similar(d, uff)))
        dist = std::min(dist, distToLine(point, at(2.0f, -1.0f), at(0.0f, 1.0f), pd));
    }

    dist -= lw / 2.0f;
    return dist <= 0.0f ? ((cd(c, f) <= cd(c, d)) ? &f : &d) : nullptr;
  }
  else if (similar3(uf, f, d) && !similar3(u, f, d) && !similar(uf, db)) // forward steep 2:1 slant
  {
    if (similar(c, df) && higher(c, d))
    {
      // single pixel wide diagonal, don't flip
    }
    else
    {
      if (higher(c, d))
        flip = true;
      if (similar(b, d) && !similar(c, df) && !higher(c, d))
        flip = true;
    }

    if (flip)
      dist = lw - distToLine(point, at(0.0f, -0.5f), at(-1.0f, 1.5f), -pd);
    else
      dist = distToLine(point, at(1.0f, -0.5f), at(0.0f, 1.5f), pd);

    if constexpr (kCleanup)
    {
      if (!flip && similar(c, db) && !(similar3(c, db, ddb) && !similar3(c, db, dd) && !similar(f, ddb)))
        dist = std::min(dist, distToLine(point, at(1.0f, 0.0f), at(-1.0f, 2.0f), pd));
    }

    dist -= lw / 2.0f;
    return dist <= 0.0f ? ((cd(c, f) <= cd(c, d)) ? &f : &d) : nullptr;
  }
  else if (similar(f, d)) // 45 diagonal
  {
    if (similar(c, df) && higher(c, f))
    {
      if (!similar(c, dd) && !similar(c, ff)) // line against triple color stripe
        flip = true;
    }
    else
    {
      if (higher(c, f))
        flip = true;
      if (!similar(c, b) && similar4(b, f, d, u))
        flip = true;
    }
    // single pixel 2:1 slope
    if ((((similar(f, db) && similar3(u, f, df)) || (similar(uf, d) && similar3(b, d, df))) && !similar(c, df)))
      flip = true;

    if (flip)
      dist = lw - distToLine(point, at(1.0f, -1.0f), at(-1.0f, 1.0f), -pd);
    else
      dist = distToLine(point, at(1.0f, 0.0f), at(0.0f, 1.0f), pd);

    if constexpr (kCleanup)
    {
      if (!flip && similar3(c, uf, uff) && !similar3(c, uf, ff) && !similar(d, uff))
        dist = std::max(dist, distToLine(point, at(1.5f, 0.0f), at(-0.5f, 1.0f), pd));
      if (!flip && similar3(ddb, db, c) && !similar3(dd, db, c) && !similar(ddb, f))
        dist = std::max(dist, distToLine(point, at(1.0f, -0.5f), at(0.0f, 1.5f), pd));
    }

    dist -= lw / 2.0f;
    return dist <= 0.0f ? ((cd(c, f) <= cd(c, d)) ? &f : &d) : nullptr;
  }
  else if (similar3(ff, df, d) && !similar3(ff, df, c) && !similar(uff, d)) // far corner of shallow slant
  {
    if (similar(f, dff) && higher(f, ff))
    {
      // single pixel wide diagonal, don't flip
    }
    else
    {
      if (higher(f, ff))
        flip = true;
      if (similar(uf, ff) && !similar(f, dff) && !higher(f, uf))
        flip = true;
    }

    if (flip)
      dist = lw - distToLine(point, at(2.5f, -1.0f), at(0.5f, 0.0f), -pd);
    else
      dist = distToLine(point, at(2.5f, 0.0f), at(0.5f, 1.0f), pd);

    dist -= lw / 2.0f;
    return dist <= 0.0f ? ((cd(f, ff) <= cd(f, df)) ? &ff : &df) : nullptr;
  }
  else if (similar3(f, df, dd) && !similar3(c, df, dd) && !similar(f, ddb)) // far corner of steep slant
  {
    if (similar(d, ddf) && higher(d, dd))
    {
      // single pixel wide diagonal, don't flip
    }
    else
    {
      if (higher(d, dd))
        flip = true;
      if (similar(db, dd) && !similar(d, ddf) && !higher(d, dd))
        flip = true;
    }

    if (flip)
      dist = lw - distToLine(point, at(0.0f, 0.5f), at(-1.0f, 2.5f), -pd);
    else
      dist = distToLine(point, at(1.0f, 0.5f), at(0.0f, 2.5f), pd);

    dist -= lw / 2.0f;
    return dist <= 0.0f ? ((cd(d, df) <= cd(d, dd)) ? &df : &dd) : nullptr;
  }
  return nullptr;
}

// Source image converted to Px, with transparent pixels outside its bounds.
class PxImage
{
public:
  PxImage(const Image* img, const Palette* palette)
    : m_w(img->width())
    , m_h(img->height())
    , m_px(static_cast<size_t>(m_w) * m_h)
    , m_outside{}
  {
    const color_t maskColor = img->maskColor();
    m_outside.raw = (img->pixelFormat() == IMAGE_INDEXED) ? maskColor : 0;

    for (int y = 0; y < m_h; ++y)
    {
      for (int x = 0; x < m_w; ++x)
      {
        Px& p = m_px[static_cast<size_t>(y) * m_w + x];
        switch (img->pixelFormat())
        {
        case IMAGE_RGB:
        {
          const color_t c = get_pixel_fast<RgbTraits>(img, x, y);
          // Same transparent color rule as parallelogram().
          if (rgba_geta(maskColor) != 0 && (c & rgba_rgb_mask) == (maskColor & rgba_rgb_mask))
            break;
          setRgba(p, rgba_getr(c), rgba_getg(c), rgba_getb(c), rgba_geta(c));
          p.raw = c;
          break;
        }
        case IMAGE_GRAYSCALE:
        {
          const color_t c = get_pixel_fast<GrayscaleTraits>(img, x, y);
          if (graya_geta(maskColor) != 0 && (c & graya_v_mask) == (maskColor & graya_v_mask))
            break;
          const int v = graya_getv(c);
          setRgba(p, v, v, v, graya_geta(c));
          p.raw = c;
          break;
        }
        case IMAGE_INDEXED:
        {
          const color_t c = get_pixel_fast<IndexedTraits>(img, x, y);
          if (c == maskColor)
            setRgba(p, 0, 0, 0, 0);
          else if (palette)
          {
            const color_t e = palette->getEntry(c);
            setRgba(p, rgba_getr(e), rgba_getg(e), rgba_getb(e), rgba_geta(e));
          }
          else
            setRgba(p, c & 0xff, c & 0xff, c & 0xff, 255);
          p.raw = c;
          break;
        }
        case IMAGE_BITMAP:
        {
          const color_t c = get_pixel_fast<BitmapTraits>(img, x, y);
          setRgba(p, 255, 255, 255, c ? 255 : 0);
          p.raw = c;
          break;
        }
        }
      }
    }
  }

  const Px& at(int x, int y) const
  {
    if (x < 0 || y < 0 || x >= m_w || y >= m_h)
      return m_outside;
    return m_px[static_cast<size_t>(y) * m_w + x];
  }

private:
  static void setRgba(Px& p, int r, int g, int b, int a)
  {
    p.r = r / 255.0f;
    p.g = g / 255.0f;
    p.b = b / 255.0f;
    p.a = a / 255.0f;
  }

  int m_w, m_h;
  std::vector<Px> m_px;
  Px m_outside;
};

// Color of the sample at source position (sx, sy), in source pixel units.
const Px& sample(const PxImage& img, double sx, double sy)
{
  const int ix = static_cast<int>(std::floor(sx));
  const int iy = static_cast<int>(std::floor(sy));
  const V2 local = {static_cast<float>(sx - ix), static_cast<float>(sy - iy)};
  const V2 pd = {local.x >= 0.5f ? 1.0f : -1.0f, local.y >= 0.5f ? 1.0f : -1.0f};

  const auto n = [&](int dx, int dy) -> const Px& { return img.at(ix + dx * int(pd.x), iy + dy * int(pd.y)); };

  const Px &uub = n(-1, -2), &uu = n(0, -2), &uuf = n(1, -2);
  const Px &ubb = n(-2, -2), &ub = n(-1, -1), &u = n(0, -1), &uf = n(1, -1), &uff = n(2, -1);
  const Px &bb = n(-2, 0), &b = n(-1, 0), &c = n(0, 0), &f = n(1, 0), &ff = n(2, 0);
  const Px &dbb = n(-2, 1), &db = n(-1, 1), &d = n(0, 1), &df = n(1, 1), &dff = n(2, 1);
  const Px &ddb = n(-1, 2), &dd = n(0, 2), &ddf = n(1, 2);

  const Px* col = &c;
  // Slices from neighbor pixels only ever reach the corner, back and up quadrants.
  if (const Px* p = sliceDist(local, {1, 1}, pd, ub, u, uf, uff, b, c, f, ff, db, d, df, dff, ddb, dd, ddf))
    col = p;
  if (const Px* p = sliceDist(local, {-1, 1}, pd, uf, u, ub, ubb, f, c, b, bb, df, d, db, dbb, ddf, dd, ddb))
    col = p;
  if (const Px* p = sliceDist(local, {1, -1}, pd, db, d, df, dff, b, c, f, ff, ub, u, uf, uff, uub, uu, uuf))
    col = p;
  return *col;
}

void putPixel(Image* dst, int x, int y, color_t c, color_t maskColor)
{
  switch (dst->pixelFormat())
  {
  case IMAGE_RGB:
    put_pixel_fast<RgbTraits>(dst, x, y, rgba_blender_normal(get_pixel_fast<RgbTraits>(dst, x, y), c));
    break;
  case IMAGE_GRAYSCALE:
    put_pixel_fast<GrayscaleTraits>(dst, x, y,
                                    graya_blender_normal(get_pixel_fast<GrayscaleTraits>(dst, x, y), c, 255));
    break;
  case IMAGE_INDEXED:
    if (c != maskColor)
      put_pixel_fast<IndexedTraits>(dst, x, y, c);
    break;
  case IMAGE_BITMAP:
    if (c != 0)
      put_pixel_fast<BitmapTraits>(dst, x, y, c);
    break;
  }
}

} // namespace

/*    1-----2
      |     |
      4-----3
 */
void cleanedge_image(Image* dst, const Image* src, const Image* mask, double x1, double y1, double x2, double y2,
                     double x3, double y3, double x4, double y4, const Palette* palette)
{
  const int w = src->width();
  const int h = src->height();
  if (w == 0 || h == 0)
    return;

  // Inverse of the (e1, e2) basis that maps the source rectangle to the parallelogram.
  const double e1x = x2 - x1, e1y = y2 - y1;
  const double e2x = x4 - x1, e2y = y4 - y1;
  const double det = e1x * e2y - e1y * e2x;
  if (det == 0.0)
    return;

  const int xmin = std::max(0, int(std::floor(std::min({x1, x2, x3, x4}))));
  const int xmax = std::min(dst->width() - 1, int(std::ceil(std::max({x1, x2, x3, x4}))));
  const int ymin = std::max(0, int(std::floor(std::min({y1, y2, y3, y4}))));
  const int ymax = std::min(dst->height() - 1, int(std::ceil(std::max({y1, y2, y3, y4}))));

  const PxImage img(src, palette);
  const color_t maskColor = src->maskColor();
  const gfx::Rect maskBounds = (mask ? mask->bounds() : src->bounds());

  for (int y = ymin; y <= ymax; ++y)
  {
    for (int x = xmin; x <= xmax; ++x)
    {
      // A destination pixel is drawn if its center is covered by the source.
      const double dx = x + 0.5 - x1, dy = y + 0.5 - y1;
      const double u = (dx * e2y - dy * e2x) / det;
      const double v = (e1x * dy - e1y * dx) / det;
      if (u < 0.0 || u >= 1.0 || v < 0.0 || v >= 1.0)
        continue;

      const double sx = u * w, sy = v * h;
      if (mask && !(maskBounds.contains(static_cast<int>(sx), static_cast<int>(sy)) &&
                    get_pixel_fast<BitmapTraits>(mask, static_cast<int>(sx), static_cast<int>(sy))))
        continue;

      putPixel(dst, x, y, sample(img, sx, sy).raw, maskColor);
    }
  }
}

} // namespace doc::algorithm
