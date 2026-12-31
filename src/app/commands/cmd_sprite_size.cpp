// Aseprite    | Copyright (C) 2001-2016 David Capello
// LibreSprite | Copyright (C) 2016-2026 LibreSprite contributors
// Besprited   | Copyright (C) 2026      Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "app/app.h"
#include "app/commands/cmd_sprite_size.h"
#include "app/commands/command.h"
#include "app/commands/param_names.h"
#include "app/commands/params.h"
#include "app/context.h"
#include "app/context_access.h"
#include "app/document_api.h"
#include "app/ini_file.h"
#include "app/job.h"
#include "app/modules/gui.h"
#include "app/modules/i18n.h"
#include "app/modules/palettes.h"
#include "app/transaction.h"
#include "base/bind.h"
#include "doc/algorithm/resize_image.h"
#include "doc/cel.h"
#include "doc/cels_range.h"
#include "doc/image.h"
#include "doc/layer.h"
#include "doc/mask.h"
#include "doc/primitives.h"
#include "doc/sprite.h"
#include "ui/ui.h"

#include "sprite_size.xml.h"

#include <memory>

#define PERC_FORMAT "%.1f"

namespace app
{

using namespace ui;
using doc::algorithm::ResizeMethod;

class SpriteSizeJob : public Job
{
  ContextWriter m_writer;
  Document* m_document;
  Sprite* m_sprite;
  int m_new_width;
  int m_new_height;
  ResizeMethod m_resize_method;

  int scale_x(int x) const { return x * m_new_width / m_sprite->width(); }
  int scale_y(int y) const { return y * m_new_height / m_sprite->height(); }

public:
  SpriteSizeJob(const ContextReader& reader, int new_width, int new_height, ResizeMethod resize_method)
    : Job(i18n("Sprite Size"))
    , m_writer(reader)
    , m_document(m_writer.document())
    , m_sprite(m_writer.sprite())
  {
    m_new_width = new_width;
    m_new_height = new_height;
    m_resize_method = resize_method;
  }

protected:
  /**
   * [working thread]
   */
  // GCC false positive: destroying a shared_ptr<Image> here is misreported
  // as an out-of-bounds std::mutex access. See GCC PR 108088.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
#endif
  void onJob() override
  {
    Transaction transaction(m_writer.context(), "Sprite Size");
    DocumentApi api = m_writer.document()->getApi(transaction);

    int cels_count = 0;
    for (auto cel : m_sprite->uniqueCels())
    { // TODO add size() member function to CelsRange
      (void)cel;
      ++cels_count;
    }

    // Whole factor for the pixel-art scalers, the same for every cel.
    const int scale = std::max((m_new_width + m_sprite->width() - 1) / m_sprite->width(),
                               (m_new_height + m_sprite->height() - 1) / m_sprite->height());

    // For each cel...
    int progress = 0;
    for (auto cel : m_sprite->uniqueCels())
    {
      // Change its location
      api.setCelPosition(m_sprite, cel, scale_x(cel->x()), scale_y(cel->y()));

      // Get cel's image
      Image* image = cel->image();
      if (image && !cel->link())
      {
        // Resize the image
        int w = scale_x(image->width());
        int h = scale_y(image->height());
        ImageRef new_image(Image::create(image->pixelFormat(), MAX(1, w), MAX(1, h)));
        new_image->setMaskColor(image->maskColor());

        doc::algorithm::fixup_image_transparent_colors(image);
        doc::algorithm::resize_image(image, new_image.get(), m_resize_method, m_sprite->palette(cel->frame()),
                                     m_sprite->rgbMap(cel->frame()),
                                     (cel->layer()->isBackground() ? -1 : m_sprite->transparentColor()), scale);

        api.replaceImage(m_sprite, cel->imageRef(), new_image);
      }

      jobProgress((float)progress / cels_count);
      ++progress;

      // cancel all the operation?
      if (isCanceled())
        return; // Transaction destructor will undo all operations
    }

    // Resize mask
    if (m_document->isMaskVisible())
    {
      ImageRef old_bitmap(crop_image(m_document->mask()->bitmap(), -1, -1, m_document->mask()->bitmap()->width() + 2,
                                     m_document->mask()->bitmap()->height() + 2, 0));

      int w = scale_x(old_bitmap->width());
      int h = scale_y(old_bitmap->height());
      auto new_mask = std::make_unique<Mask>();
      new_mask->replace(gfx::Rect(scale_x(m_document->mask()->bounds().x - 1),
                                  scale_y(m_document->mask()->bounds().y - 1), MAX(1, w), MAX(1, h)));
      algorithm::resize_image(old_bitmap.get(), new_mask->bitmap(), m_resize_method,
                              m_sprite->palette(0), // Ignored
                              m_sprite->rgbMap(0),  // Ignored
                              -1,                   // Ignored
                              scale);               // As the cels

      // Reshrink
      new_mask->intersect(new_mask->bounds());

      // Copy new mask
      api.copyToCurrentMask(new_mask.get());

      // Regenerate mask
      m_document->resetTransformation();
      m_document->generateMaskBoundaries();
    }

    // resize sprite
    api.setSpriteSize(m_sprite, m_new_width, m_new_height);

    // commit changes
    transaction.commit();
  }
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
};

class SpriteSizeWindow : public app::gen::SpriteSize
{
public:
  SpriteSizeWindow(Context* ctx, int new_width, int new_height)
    : m_ctx(ctx)
  {
    lockRatio()->Click.connect(base::Bind<void>(&SpriteSizeWindow::onLockRatioClick, this));
    widthPx()->Change.connect(base::Bind<void>(&SpriteSizeWindow::onWidthPxChange, this));
    heightPx()->Change.connect(base::Bind<void>(&SpriteSizeWindow::onHeightPxChange, this));
    widthPerc()->Change.connect(base::Bind<void>(&SpriteSizeWindow::onWidthPercChange, this));
    heightPerc()->Change.connect(base::Bind<void>(&SpriteSizeWindow::onHeightPercChange, this));

    widthPx()->setTextf("%d", new_width);
    heightPx()->setTextf("%d", new_height);

    static_assert(doc::algorithm::RESIZE_METHOD_NEAREST_NEIGHBOR == 0 && doc::algorithm::RESIZE_METHOD_BILINEAR == 1 &&
                      doc::algorithm::RESIZE_METHOD_ROTSPRITE == 2 && doc::algorithm::RESIZE_METHOD_HQX == 3 &&
                      doc::algorithm::RESIZE_METHOD_XBR == 4,
                  "ResizeMethod enum has changed");
    method()->addItem("Nearest-neighbor");
    method()->addItem("Bilinear");
    method()->addItem("RotSprite");
    method()->addItem("HQx");
    method()->addItem("xBR");
    method()->setSelectedItemIndex(
        get_config_int("SpriteSize", "Method", doc::algorithm::RESIZE_METHOD_NEAREST_NEIGHBOR));
  }

private:
  void onLockRatioClick()
  {
    const ContextReader reader(m_ctx);
    onWidthPxChange();
  }

  void onWidthPxChange()
  {
    const ContextReader reader(m_ctx);
    const Sprite* sprite(reader.sprite());
    int width = widthPx()->textInt();
    double perc = 100.0 * width / sprite->width();

    widthPerc()->setTextf(PERC_FORMAT, perc);

    if (lockRatio()->isSelected())
    {
      heightPerc()->setTextf(PERC_FORMAT, perc);
      heightPx()->setTextf("%d", sprite->height() * width / sprite->width());
    }
  }

  void onHeightPxChange()
  {
    const ContextReader reader(m_ctx);
    const Sprite* sprite(reader.sprite());
    int height = heightPx()->textInt();
    double perc = 100.0 * height / sprite->height();

    heightPerc()->setTextf(PERC_FORMAT, perc);

    if (lockRatio()->isSelected())
    {
      widthPerc()->setTextf(PERC_FORMAT, perc);
      widthPx()->setTextf("%d", sprite->width() * height / sprite->height());
    }
  }

  void onWidthPercChange()
  {
    const ContextReader reader(m_ctx);
    const Sprite* sprite(reader.sprite());
    double width = widthPerc()->textDouble();

    widthPx()->setTextf("%d", (int)(sprite->width() * width / 100));

    if (lockRatio()->isSelected())
    {
      heightPx()->setTextf("%d", (int)(sprite->height() * width / 100));
      heightPerc()->setText(widthPerc()->text());
    }
  }

  void onHeightPercChange()
  {
    const ContextReader reader(m_ctx);
    const Sprite* sprite(reader.sprite());
    double height = heightPerc()->textDouble();

    heightPx()->setTextf("%d", (int)(sprite->height() * height / 100));

    if (lockRatio()->isSelected())
    {
      widthPx()->setTextf("%d", (int)(sprite->width() * height / 100));
      widthPerc()->setText(heightPerc()->text());
    }
  }

  Context* m_ctx;
};

SpriteSizeCommand::SpriteSizeCommand()
  : Command("SpriteSize", "Sprite Size", CmdRecordableFlag)
{
  m_useUI = true;
  m_width = 0;
  m_height = 0;
  m_scaleX = 1.0;
  m_scaleY = 1.0;
  m_resizeMethod = doc::algorithm::RESIZE_METHOD_NEAREST_NEIGHBOR;
}

void SpriteSizeCommand::onLoadParams(const Params& params)
{
  std::string useUI = params.get(param::kUseUi);
  m_useUI = (useUI.empty() || (useUI == "true"));

  std::string width = params.get(param::kWidth);
  if (!width.empty())
  {
    m_width = std::strtol(width.c_str(), nullptr, 10);
  }
  else
    m_width = 0;

  std::string height = params.get(param::kHeight);
  if (!height.empty())
  {
    m_height = std::strtol(height.c_str(), nullptr, 10);
  }
  else
    m_height = 0;

  std::string resize_method = params.get(param::kResizeMethod);
  if (!resize_method.empty())
  {
    if (resize_method == "bilinear")
      m_resizeMethod = doc::algorithm::RESIZE_METHOD_BILINEAR;
    else if (resize_method == "rotsprite")
      m_resizeMethod = doc::algorithm::RESIZE_METHOD_ROTSPRITE;
    else if (resize_method == "hqx")
      m_resizeMethod = doc::algorithm::RESIZE_METHOD_HQX;
    else if (resize_method == "xbr")
      m_resizeMethod = doc::algorithm::RESIZE_METHOD_XBR;
    else
      m_resizeMethod = doc::algorithm::RESIZE_METHOD_NEAREST_NEIGHBOR;
  }
  else
    m_resizeMethod = doc::algorithm::RESIZE_METHOD_NEAREST_NEIGHBOR;
}

std::vector<CommandParamInfo> SpriteSizeCommand::onDescribeParams() const
{
  return {
      {param::kUseUi, "Show the sprite size dialog (true or false).", false, "true"},
      {param::kWidth, "New width in pixels. Empty keeps the current width.", false, ""},
      {param::kHeight, "New height in pixels. Empty keeps the current height.", false, ""},
      {param::kResizeMethod, "Resize algorithm: nearest-neighbor, bilinear, rotsprite, hqx or xbr.", false,
       "nearest-neighbor"},
  };
}

bool SpriteSizeCommand::onEnabled(Context* context)
{
  return context->checkFlags(ContextFlags::ActiveDocumentIsWritable | ContextFlags::HasActiveSprite);
}

void SpriteSizeCommand::onExecute(Context* context)
{
  const ContextReader reader(context);
  const Sprite* sprite(reader.sprite());
  int new_width = (m_width ? m_width : int(sprite->width() * m_scaleX));
  int new_height = (m_height ? m_height : int(sprite->height() * m_scaleY));
  ResizeMethod resize_method = m_resizeMethod;

  if (m_useUI && App::instance()->isGui())
  {
    SpriteSizeWindow window(context, new_width, new_height);
    window.remapWindow();
    window.centerWindow();

    load_window_pos(&window, "SpriteSize");
    window.setVisible(true);
    window.openWindowInForeground();
    save_window_pos(&window, "SpriteSize");

    if (window.closer() != window.ok())
      return;

    new_width = window.widthPx()->textInt();
    new_height = window.heightPx()->textInt();
    resize_method = (ResizeMethod)window.method()->getSelectedItemIndex();

    set_config_int("SpriteSize", "Method", resize_method);
  }

  {
    SpriteSizeJob job(reader, new_width, new_height, resize_method);
    job.startJob();
    job.waitJob();
  }

  update_screen_for_document(reader.document());
}

std::unique_ptr<Command> CommandFactory::createSpriteSizeCommand()
{
  return std::make_unique<SpriteSizeCommand>();
}

} // namespace app
