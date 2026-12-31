// Aseprite    | Copyright (C) 2015 David Capello
// LibreSprite | Copyright (C) 2021 LibreSprite contributors
// Besprited   | Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#pragma once

#include "app/tools/stroke.h"
#include "gfx/point.h"

#include <cmath>
#include <vector>

namespace app::tools
{

class ToolLoop;

// Symmetry origins are multiples of 0.5: whole values fall between pixels,
// half values cross the middle of a pixel.

// Zoom scale from which the origin can be placed in the middle of a pixel.
constexpr double kHalfPixelSymmetryZoom = 6.0;

inline double snap_symmetry_axis(double value, double zoomScale)
{
  double step = (zoomScale >= kHalfPixelSymmetryZoom ? 0.5 : 1.0);
  return std::round(value / step) * step;
}

// The origin is stored doubled, so the mirroring stays in integers.
inline int doubled_symmetry_axis(double value)
{
  return int(std::lround(2.0 * value));
}

// Diagonal and 90 degree modes only map pixels onto pixels if both
// coordinates have the same fraction.
bool symmetry_needs_matching_fractions(int mode);

// Returns "other" moved by half a pixel if needed to match the fraction of "leader".
double match_symmetry_fraction(double other, double leader);

// The origin actually used for the given mode (Y follows X when they must match).
gfx::PointF symmetry_origin(int mode, double x, double y);

// This class controls user input.
class Symmetry
{
public:
  virtual ~Symmetry() {}

  // The "stroke" must be relative to the sprite origin.
  virtual void generateStrokes(const Stroke& stroke, Strokes& strokes, ToolLoop* loop) = 0;
};

class HorizontalSymmetry : public Symmetry
{
public:
  HorizontalSymmetry(double x)
    : m_x2(doubled_symmetry_axis(x))
  {
  }
  void generateStrokes(const Stroke& mainStroke, Strokes& strokes, ToolLoop* loop) override;

private:
  int m_x2;
};

class VerticalSymmetry : public Symmetry
{
public:
  VerticalSymmetry(double y)
    : m_y2(doubled_symmetry_axis(y))
  {
  }
  void generateStrokes(const Stroke& mainStroke, Strokes& strokes, ToolLoop* loop) override;

private:
  int m_y2;
};

// Reflects across the "/" diagonal (slope -1) through (x,y).
class Diagonal45Symmetry : public Symmetry
{
public:
  Diagonal45Symmetry(double x, double y)
    : m_x2(doubled_symmetry_axis(x))
    , m_y2(doubled_symmetry_axis(y))
  {
  }
  void generateStrokes(const Stroke& mainStroke, Strokes& strokes, ToolLoop* loop) override;

private:
  int m_x2, m_y2;
};

// Reflects across the "\" diagonal (slope +1) through (x,y).
class Diagonal135Symmetry : public Symmetry
{
public:
  Diagonal135Symmetry(double x, double y)
    : m_x2(doubled_symmetry_axis(x))
    , m_y2(doubled_symmetry_axis(y))
  {
  }
  void generateStrokes(const Stroke& mainStroke, Strokes& strokes, ToolLoop* loop) override;

private:
  int m_x2, m_y2;
};

// Point (180deg) reflection about (x,y): equivalent to mirroring
// horizontally and then flipping that mirrored copy vertically, but
// produces a single rotated companion stroke rather than a 4-way tile.
class Rotational180Symmetry : public Symmetry
{
public:
  Rotational180Symmetry(double x, double y)
    : m_x2(doubled_symmetry_axis(x))
    , m_y2(doubled_symmetry_axis(y))
  {
  }
  void generateStrokes(const Stroke& mainStroke, Strokes& strokes, ToolLoop* loop) override;

private:
  int m_x2, m_y2;
};

// Full 4-way dihedral symmetry about (x,y): each of the 4 quadrants is
// the previous one (going top-left, top-right, bottom-right,
// bottom-left) rotated 90deg clockwise about the origin.
class Rotational90Symmetry : public Symmetry
{
public:
  Rotational90Symmetry(double x, double y)
    : m_x2(doubled_symmetry_axis(x))
    , m_y2(doubled_symmetry_axis(y))
  {
  }
  void generateStrokes(const Stroke& mainStroke, Strokes& strokes, ToolLoop* loop) override;

private:
  int m_x2, m_y2;
};

// Combines any subset of the HORIZONTAL/VERTICAL/DIAGONAL_45/DIAGONAL_135
// app::gen::SymmetryMode bit flags, doubling the stroke set for each
// active axis (so e.g. HORIZONTAL|VERTICAL produces the 4 strokes of the
// former "BOTH" mode).
class CompositeSymmetry : public Symmetry
{
public:
  CompositeSymmetry(int flags, double x, double y)
    : m_flags(flags)
    , m_x(x)
    , m_y(y)
  {
  }
  void generateStrokes(const Stroke& mainStroke, Strokes& strokes, ToolLoop* loop) override;

private:
  int m_flags;
  double m_x, m_y;
};

} // namespace app::tools
