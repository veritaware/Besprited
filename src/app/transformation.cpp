// Aseprite  | Copyright (C) 2001-2016 David Capello
// Besprited | Copyright (C) 2026      Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "app/transformation.h"

#include "base/pi.h"
#include "gfx/size.h"

#include <algorithm>
#include <cmath>

namespace app
{

using namespace gfx;

Transformation::Transformation()
{
  m_bounds.x = 0;
  m_bounds.y = 0;
  m_bounds.w = 0;
  m_bounds.h = 0;
  m_angle = 0.0;
  m_pivot.x = 0;
  m_pivot.y = 0;
}

Transformation::Transformation(const RectF& bounds)
  : m_bounds(bounds)
{
  m_angle = 0.0;
  m_pivot.x = bounds.x + bounds.w / 2;
  m_pivot.y = bounds.y + bounds.h / 2;
}

void Transformation::transformBox(Corners& corners) const
{
  // TODO We could create a composed 4x4 matrix with all
  // transformation and apply the same matrix to avoid calling
  // rotatePoint/cos/sin functions 4 times, anyway, it's not
  // critical at this point.

  corners = m_bounds;
  for (std::size_t c = 0; c < corners.size(); ++c)
    corners[c] = Transformation::rotatePoint(corners[c], m_pivot, m_angle);
}

void Transformation::displacePivotTo(const PointF& newPivot)
{
  // Calculate the rotated corners
  Corners corners;
  transformBox(corners);

  // Rotate-back (-angle) the position of the rotated origin (corners[0])
  // using the new pivot.
  PointF newBoundsOrigin = rotatePoint(corners.leftTop(), newPivot, -m_angle);

  // Change the new pivot.
  m_pivot = newPivot;
  m_bounds = RectF(newBoundsOrigin, m_bounds.size());
}

PointF Transformation::rotatePoint(const PointF& point, const PointF& pivot, double angle)
{
  // Not fixmath: its cos/sin tables round the angle to steps of 360/512 deg.
  const double cos = std::cos(-angle);
  const double sin = std::sin(-angle);
  const double dx = point.x - pivot.x;
  const double dy = point.y - pivot.y;
  // Callers truncate with int(), so 30.999999999999996 must become 31.
  const auto snap = [](double v) { return std::fabs(v - std::round(v)) < 1e-6 ? std::round(v) : v; };
  return PointF(snap(pivot.x + dx * cos - dy * sin), snap(pivot.y + dy * cos + dx * sin));
}

Rect Transformation::Corners::pixelBounds() const
{
  const auto [left, right] = std::minmax({leftTop().x, rightTop().x, rightBottom().x, leftBottom().x});
  const auto [top, bottom] = std::minmax({leftTop().y, rightTop().y, rightBottom().y, leftBottom().y});
  const int x = int(std::floor(left));
  const int y = int(std::floor(top));
  // Never empty, as images of zero size cannot be drawn into.
  return Rect(x, y, std::max(1, int(std::ceil(right)) - x), std::max(1, int(std::ceil(bottom)) - y));
}

void Transformation::transformPixelBox(const Size& srcSize, Corners& corners) const
{
  if (!isUnscaledQuarterTurn(srcSize))
  {
    transformBox(corners);
    return;
  }

  // Exact turns must copy pixels 1:1, so use the exact angle and drop the
  // half-pixel offset left by pivots of odd+even sized images.
  Transformation exact(*this);
  exact.m_angle = std::round(m_angle * 2.0 / PI) * PI / 2.0;
  exact.transformBox(corners);

  for (std::size_t i = 0; i < corners.size(); ++i)
    corners[i] = PointF(std::floor(corners[i].x), std::floor(corners[i].y));
}

bool Transformation::isUnscaledQuarterTurn(const Size& srcSize) const
{
  const double quarterTurns = m_angle * 2.0 / PI;
  return std::fabs(quarterTurns - std::round(quarterTurns)) < 1e-4 && Rect(m_bounds).size() == srcSize;
}

} // namespace app
