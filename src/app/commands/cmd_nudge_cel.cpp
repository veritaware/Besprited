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
#include "app/document_api.h"
#include "app/modules/editors.h"
#include "app/modules/gui.h"
#include "app/pref/preferences.h"
#include "app/transaction.h"
#include "app/ui/editor/editor.h"
#include "app/ui/keyboard_shortcuts.h"
#include "app/ui/status_bar.h"
#include "app/ui/timeline.h"
#include "app/util/range_utils.h"
#include "doc/cel.h"
#include "doc/layer.h"
#include "doc/mask.h"
#include "doc/sprite.h"

namespace app
{

// Moves the selected cels with the keyboard, like dragging with the Move tool.
class NudgeCelCommand : public Command
{
public:
  NudgeCelCommand();

protected:
  void onLoadParams(const Params& params) override;
  bool onEnabled(Context* context) override;
  void onExecute(Context* context) override;
  std::string onGetFriendlyName() const override;

private:
  std::string m_direction;
};

NudgeCelCommand::NudgeCelCommand()
  : Command("NudgeCel", "Move Cel", CmdUIOnlyFlag)
{
}

void NudgeCelCommand::onLoadParams(const Params& params)
{
  m_direction = params.get(param::kDirection);
}

bool NudgeCelCommand::onEnabled(Context* context)
{
  // Not while dragging with the mouse
  return context->checkFlags(ContextFlags::ActiveDocumentIsWritable | ContextFlags::HasActiveLayer) && current_editor &&
         !current_editor->hasCapture();
}

void NudgeCelCommand::onExecute(Context* context)
{
  ContextWriter writer(context);
  Document* document = writer.document();
  Layer* layer = writer.layer();
  if (!layer->isImage())
    return;

  if (layer->isBackground())
  {
    StatusBar::instance()->showTip(1000, "The background layer cannot be moved");
    return;
  }
  if (!layer->isVisible())
  {
    StatusBar::instance()->showTip(1000, "Layer '%s' is hidden", layer->name().c_str());
    return;
  }
  if (!layer->isMovable() || !layer->isEditable())
  {
    StatusBar::instance()->showTip(1000, "Layer '%s' is locked", layer->name().c_str());
    return;
  }

  auto currentCel = static_cast<LayerImage*>(layer)->cel(writer.frame());
  if (!currentCel)
  {
    StatusBar::instance()->showTip(1000, "Cel is empty, nothing to move");
    return;
  }

  const bool byGrid =
      int(KeyboardShortcuts::instance()->getCurrentActionModifiers(KeyContext::MoveTool) & KeyAction::MoveByGrid);
  const gfx::Rect grid = Preferences::instance().document(document).grid.bounds();
  const int stepX = (byGrid ? grid.w : 1);
  const int stepY = (byGrid ? grid.h : 1);

  gfx::Point delta;
  if (m_direction == "left")
    delta.x = -stepX;
  else if (m_direction == "right")
    delta.x = stepX;
  else if (m_direction == "up")
    delta.y = -stepY;
  else if (m_direction == "down")
    delta.y = stepY;
  else
    return;

  DocumentRange range = App::instance()->timeline()->range();
  if (!range.enabled())
    range = DocumentRange(currentCel.get());

  {
    Transaction transaction(writer.context(), "Cel Movement", ModifyDocument);
    DocumentApi api = document->getApi(transaction);

    for (auto cel : get_unique_cels(writer.sprite(), range))
    {
      if (cel->layer()->isMovable() && !cel->layer()->isBackground())
        api.setCelPosition(writer.sprite(), cel, cel->x() + delta.x, cel->y() + delta.y);
    }

    // The selection follows the cel
    if (document->isMaskVisible())
    {
      const gfx::Point origin = document->mask()->bounds().origin();
      api.setMaskPosition(origin.x + delta.x, origin.y + delta.y);
    }

    transaction.commit();
  }

  if (document->isMaskVisible())
    document->generateMaskBoundaries();
  update_screen_for_document(document);
}

std::string NudgeCelCommand::onGetFriendlyName() const
{
  std::string text = "Move Cel";
  if (m_direction == "left")
    text += " Left";
  else if (m_direction == "right")
    text += " Right";
  else if (m_direction == "up")
    text += " Up";
  else if (m_direction == "down")
    text += " Down";
  return text;
}

std::unique_ptr<Command> CommandFactory::createNudgeCelCommand()
{
  return std::make_unique<NudgeCelCommand>();
}

} // namespace app
