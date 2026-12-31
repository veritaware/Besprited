// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "app/app.h"
#include "app/commands/command.h"
#include "app/commands/param_names.h"
#include "app/commands/params.h"
#include "app/context_access.h"
#include "app/modules/editors.h"
#include "app/pref/preferences.h"
#include "app/tools/symmetry.h"
#include "app/ui/editor/editor.h"
#include "doc/sprite.h"
#include "ui/view.h"

namespace app
{

class ResetSymmetryCommand : public Command
{
public:
  ResetSymmetryCommand();

protected:
  void onLoadParams(const Params& params) override;
  std::vector<CommandParamInfo> onDescribeParams() const override;
  bool onEnabled(Context* context) override;
  void onExecute(Context* context) override;

private:
  enum class Target
  {
    Center,
    ViewCenter
  };

  Target m_target = Target::Center;
};

ResetSymmetryCommand::ResetSymmetryCommand()
  : Command("ResetSymmetry", "Reset Symmetry", CmdUIOnlyFlag)
{
}

void ResetSymmetryCommand::onLoadParams(const Params& params)
{
  m_target = (params.get(param::kTarget) == "view" ? Target::ViewCenter : Target::Center);
}

std::vector<CommandParamInfo> ResetSymmetryCommand::onDescribeParams() const
{
  return {
      {"target", "view centers on the view; default centers on the sprite.", false, ""},
  };
}

bool ResetSymmetryCommand::onEnabled(Context* context)
{
  return context->checkFlags(ContextFlags::ActiveDocumentIsWritable | ContextFlags::HasActiveSprite);
}

void ResetSymmetryCommand::onExecute(Context* context)
{
  const ContextReader reader(context);
  const Document* doc = reader.document();
  const Sprite* sprite = reader.sprite();

  gfx::PointF pos(sprite->width() / 2.0, sprite->height() / 2.0);

  if (m_target == Target::ViewCenter && current_editor)
  {
    const gfx::Point center = ui::View::getView(current_editor)->viewportBounds().center();
    const gfx::Point spriteOrigin = current_editor->editorToScreen(gfx::Point(0, 0));
    const double scale = current_editor->zoom().scale();
    pos.x = tools::snap_symmetry_axis((center.x - spriteOrigin.x) / scale, scale);
    pos.y = tools::snap_symmetry_axis((center.y - spriteOrigin.y) / scale, scale);
    pos.x = MID(0.0, pos.x, double(sprite->width()));
    pos.y = MID(0.0, pos.y, double(sprite->height()));
  }

  auto& symmetry = Preferences::instance().document(doc).symmetry;
  symmetry.xAxis(pos.x);
  symmetry.yAxis(pos.y);

  if (current_editor)
    current_editor->invalidate();
}

std::unique_ptr<Command> CommandFactory::createResetSymmetryCommand()
{
  return std::make_unique<ResetSymmetryCommand>();
}

} // namespace app
