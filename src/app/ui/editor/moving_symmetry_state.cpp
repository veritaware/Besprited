// Aseprite    | Copyright (C) 2015 David Capello
// LibreSprite | Copyright (C) 2021 LibreSprite contributors
// Besprited   | Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "app/ui/editor/moving_symmetry_state.h"

#include "app/tools/symmetry.h"
#include "app/ui/editor/editor.h"
#include "app/ui/status_bar.h"
#include "ui/message.h"

#include <cmath>

namespace app
{

using namespace ui;

MovingSymmetryState::MovingSymmetryState(Editor* editor, MouseMessage* msg, Axis axis, Option<double>& xAxis,
                                         Option<double>& yAxis)
  : m_symmetryAxis(axis)
  , m_xAxis(xAxis)
  , m_yAxis(yAxis)
  , m_xAxisStart(xAxis())
  , m_yAxisStart(yAxis())
{
  // Start from the origin as drawn, which may differ from the stored one.
  const int mode = (int)Preferences::instance().document(editor->document()).symmetry.mode();
  m_yAxisStart = tools::symmetry_origin(mode, m_xAxisStart, m_yAxisStart).y;
  m_grab = spritePos(editor, msg->position());

  beginDrag(editor, msg->position());
}

MovingSymmetryState::~MovingSymmetryState() = default;

gfx::PointF MovingSymmetryState::spritePos(Editor* editor, const gfx::Point& screenPos)
{
  const gfx::Point offset = screenPos - editor->editorToScreen(gfx::Point(0, 0));
  return gfx::PointF(offset) / editor->zoom().scale();
}

void MovingSymmetryState::onDrag(Editor* editor, const gfx::Point& delta)
{
  const double scale = editor->zoom().scale();
  const int mode = (int)Preferences::instance().document(editor->document()).symmetry.mode();
  const bool matching = tools::symmetry_needs_matching_fractions(mode);
  const double width = editor->sprite()->width();
  const double height = editor->sprite()->height();
  const double margin = (scale >= tools::kHalfPixelSymmetryZoom ? 0.5 : 1.0);
  const gfx::PointF move = spritePos(editor, dragStart() + delta) - m_grab;

  // A coordinate the mouse didn't move along keeps its value, even if it
  // isn't one that could be snapped to at this zoom.
  auto dragged = [&](double start, double offset, double size)
  { return offset == 0.0 ? start : MID(margin, tools::snap_symmetry_axis(start + offset, scale), size - margin); };
  // Keeps the other coordinate on the leader's fraction. Computed from its
  // start value, so it doesn't creep while the mouse goes back and forth.
  auto follow = [](double value, double leader, double size)
  {
    value = tools::match_symmetry_fraction(value, leader);
    return value > size - 0.5 ? value - 1.0 : value;
  };

  const double x = dragged(m_xAxisStart, move.x, width);
  const double y = dragged(m_yAxisStart, move.y, height);

  switch (m_symmetryAxis)
  {
  case Axis::HORIZONTAL:
    m_xAxis(x);
    if (matching)
      m_yAxis(follow(m_yAxisStart, x, height));
    break;
  case Axis::VERTICAL:
    m_yAxis(y);
    if (matching)
      m_xAxis(follow(m_xAxisStart, y, width));
    break;
  default:
    // Diagonal and rotational axes share a single draggable origin point,
    // so both coordinates move freely with the mouse.
    m_xAxis(x);
    if (matching)
    {
      // Nearest value to the mouse with the same fraction as X.
      const double fraction = x - std::floor(x);
      const double nearest = std::round(m_yAxisStart + move.y - fraction) + fraction;
      m_yAxis(MID(1.0 - fraction, nearest, height - 1.0 + fraction));
    }
    else
      m_yAxis(y);
    break;
  }

  // Redraw the editor.
  editor->invalidate();
}

bool MovingSymmetryState::onUpdateStatusBar(Editor* editor)
{
  switch (m_symmetryAxis)
  {
  case Axis::HORIZONTAL:
    StatusBar::instance()->setStatusText(0, "Left %3g Right %3g", m_xAxis(), editor->sprite()->width() - m_xAxis());
    break;
  case Axis::VERTICAL:
    StatusBar::instance()->setStatusText(0, "Top %3g Bottom %3g", m_yAxis(), editor->sprite()->height() - m_yAxis());
    break;
  default:
    StatusBar::instance()->setStatusText(0, "Pos %3g %3g", m_xAxis(), m_yAxis());
    break;
  }

  return true;
}

} // namespace app
