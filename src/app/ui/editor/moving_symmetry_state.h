// Aseprite    | Copyright (C) 2015-2016 David Capello
// LibreSprite | Copyright (C) 2021      LibreSprite contributors
// Besprited   | Copyright (C) 2026      Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#pragma once

#include "app/pref/preferences.h"
#include "app/ui/editor/drag_state.h"
#include "app/ui/editor/standby_state.h"
#include "app/ui/editor/symmetry_handles.h"
#include "gfx/point.h"

namespace app
{
class Editor;

class MovingSymmetryState : public DragState<StandbyState>
{
public:
  MovingSymmetryState(Editor* editor, ui::MouseMessage* msg, Axis axis, Option<double>& xAxis, Option<double>& yAxis);
  virtual ~MovingSymmetryState();

  virtual bool onUpdateStatusBar(Editor* editor) override;

  virtual bool requireBrushPreview() override { return false; }

protected:
  void onDrag(Editor* editor, const gfx::Point& delta) override;
  // Screen space, so the drag can be finer than one pixel.
  gfx::Point dragPos(Editor* editor, ui::MouseMessage* msg) const override { return msg->position(); }
  bool afterDrag(Editor* editor, ui::MouseMessage* msg) override { return StandbyState::onMouseMove(editor, msg); }

private:
  // Mouse position relative to the sprite origin, in unrounded sprite pixels.
  static gfx::PointF spritePos(Editor* editor, const gfx::Point& screenPos);

  Axis m_symmetryAxis;
  Option<double>& m_xAxis;
  Option<double>& m_yAxis;
  double m_xAxisStart;
  double m_yAxisStart;
  gfx::PointF m_grab;
};

} // namespace app
