// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "app/file/apng_format.h"

#include "app/app.h"
#include "app/console.h"
#include "app/document.h"
#include "app/file/apng_decoder.h"
#include "app/file/apng_options.h"
#include "app/file/file.h"
#include "app/file/file_format.h"
#include "app/file/file_formats_manager.h"
#include "app/file/png_codec.h"
#include "app/ini_file.h"
#include "app/modules/i18n.h"
#include "base/file_handle.h"
#include "base/fs.h"
#include "base/path.h"
#include "base/serialization.h"
#include "base/string.h"
#include "doc/doc.h"
#include "render/render.h"
#include "ui/alert.h"
#include "ui/button.h"

#include "apng_options.xml.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

#include <zlib.h>

namespace app
{

using namespace base;
using namespace base::serialization;

namespace
{

ApngOptions* document_options(FileOp* fop)
{
  return dynamic_cast<ApngOptions*>(fop->document()->getFormatOptions().get());
}

// The loop setting of the last save, for documents which don't have one.
int default_plays()
{
  return get_config_bool("APNG", "Loop", true) ? 0 : 1;
}

// Shows the dialog. "animated" is null when the file can only be animated.
// Returns false if the user cancelled.
bool ask_apng_options(bool* animated, int& plays)
{
  app::gen::ApngOptions win;
  bool loop = (plays == 0);
  if (!animated)
    win.formatChoice()->setVisible(false);
  else
  {
    win.animated()->setSelected(*animated);
    win.sequence()->setSelected(!*animated);
  }
  win.loop()->setSelected(loop);

  win.openWindowInForeground();
  if (win.closer() != win.ok())
    return false;

  if (animated)
    *animated = win.animated()->isSelected();
  set_config_bool("APNG", "Loop", win.loop()->isSelected());
  // Keep the number of plays of a loaded file.
  plays = (win.loop()->isSelected() ? 0 : std::max(plays, 1));
  return true;
}

// The file is built in memory, so a cancelled or failed save doesn't destroy
// the existing one.
class ChunkWriter
{
public:
  const std::vector<uint8_t>& output() const { return m_output; }

  void raw(const void* data, size_t size)
  {
    auto bytes = static_cast<const uint8_t*>(data);
    m_output.insert(m_output.end(), bytes, bytes + size);
  }

  void u32(uint32_t value) { big_endian::append32(m_output, value); }

  // Writes a chunk, optionally with a sequence number before the data.
  void chunk(const char* type, const uint8_t* data, size_t size, const uint32_t* sequence = nullptr)
  {
    u32(uint32_t(size + (sequence ? 4 : 0)));
    uint32_t crc = crc32(0, (const Bytef*)type, 4);
    raw(type, 4);
    if (sequence)
    {
      uint8_t bytes[4];
      big_endian::write32(bytes, *sequence);
      crc = crc32(crc, bytes, 4);
      raw(bytes, 4);
    }
    if (size)
      crc = crc32(crc, data, uInt(size));
    raw(data, size);
    u32(crc);
  }

private:
  std::vector<uint8_t> m_output;
};

// The chunks of the PNG created by encode_png().
struct PngChunk
{
  const uint8_t* type;
  const uint8_t* data;
  size_t size;
};

std::vector<PngChunk> split_chunks(const std::vector<uint8_t>& png)
{
  std::vector<PngChunk> chunks;
  for (size_t pos = 8; pos + 12 <= png.size();)
  {
    const size_t size = big_endian::read32(&png[pos]);
    chunks.push_back({&png[pos + 4], &png[pos + 8], size});
    pos += 12 + size;
  }
  return chunks;
}

// Smallest rectangle containing all the pixels which differ. APNG frames can't
// be empty, so equal frames give one pixel.
gfx::Rect changed_bounds(const Image* previous, const Image* current)
{
  const int w = current->width(), h = current->height();
  int x1 = w, y1 = h, x2 = -1, y2 = -1;
  for (int y = 0; y < h; ++y)
  {
    for (int x = 0; x < w; ++x)
    {
      if (get_pixel(previous, x, y) != get_pixel(current, x, y))
      {
        x1 = std::min(x1, x);
        x2 = std::max(x2, x);
        y1 = std::min(y1, y);
        y2 = y;
      }
    }
  }
  return (x2 < 0 ? gfx::Rect(0, 0, 1, 1) : gfx::Rect(x1, y1, x2 - x1 + 1, y2 - y1 + 1));
}

// APNG has only one palette, so these sprites are saved as RGBA.
bool palette_changes(const Sprite* sprite)
{
  for (frame_t frame(1); frame < sprite->totalFrames(); ++frame)
    if (sprite->palette(frame)->countDiff(*sprite->palette(frame_t(0)), nullptr, nullptr) > 0)
      return true;
  return false;
}

std::string error_message(ApngError error)
{
  switch (error)
  {
  case ApngError::NotPng:
    return i18n("Not a PNG file");
  case ApngError::InvalidDimensions:
    return i18n("Invalid image dimensions");
  case ApngError::InvalidData:
    break;
  }
  return i18n("Invalid PNG image data");
}

} // namespace

class ApngFormat : public FileFormat
{
  const char* onGetName() const override { return "apng"; }
  const char* onGetExtensions() const override { return "apng"; }
  int onGetFlags() const override
  {
    return FILE_SUPPORT_LOAD | FILE_SUPPORT_SAVE | FILE_SUPPORT_RGB | FILE_SUPPORT_RGBA | FILE_SUPPORT_GRAY |
           FILE_SUPPORT_GRAYA | FILE_SUPPORT_INDEXED | FILE_SUPPORT_FRAMES | FILE_SUPPORT_PALETTE_WITH_ALPHA |
           FILE_SUPPORT_GET_FORMAT_OPTIONS;
  }

  bool onLoad(FileOp* fop) override { return load_apng_document(fop); }
  bool onPostLoad(FileOp* fop) override
  {
    show_apng_load_warnings(fop);
    return true;
  }
  bool onSave(FileOp* fop) override;
  base::SharedPtr<FormatOptions> onGetFormatOptions(FileOp* fop) override;
};

static FileFormat::Regular<ApngFormat> ff{"apng"};

bool load_apng_document(FileOp* fop)
{
  FileHandle handle(open_file_with_exception(fop->filename(), "rb"));
  FILE* fp = handle.get();

  std::vector<uint8_t> file;
  uint8_t buffer[65536];
  for (size_t n; (n = std::fread(buffer, 1, sizeof(buffer), fp)) > 0;)
    file.insert(file.end(), buffer, buffer + n);

  ApngImage source;
  ApngError error;
  if (!decode_apng(file, fop->isOneFrame(), source, error))
  {
    fop->setError("%s\n", error_message(error).c_str());
    return false;
  }
  if (source.discarded == ApngDiscarded::TooLarge)
    fop->addWarning(i18n("The animation is too large, only the default image was loaded."));
  else if (source.discarded == ApngDiscarded::Damaged)
  {
    LOG("Damaged animation: %s\n", source.damage.c_str());
    fop->addWarning(i18n("The animation is damaged, only the default image was loaded."));
  }

  const PixelFormat format = source.format == ApngImage::Format::Indexed ? IMAGE_INDEXED
                             : source.format == ApngImage::Format::Graya ? IMAGE_GRAYSCALE
                                                                         : IMAGE_RGB;

  auto sprite = std::make_unique<Sprite>(format, source.width, source.height, 256);
  if (format == IMAGE_INDEXED && !source.palette.empty())
  {
    auto palette = Palette::create(int(source.palette.size()));
    int clearIndex = -1;
    for (int i = 0; i < int(source.palette.size()); ++i)
    {
      const auto& c = source.palette[i];
      palette->setEntry(i, rgba(c[0], c[1], c[2], c[3]));
      if (c[3] == 0 && clearIndex < 0)
        clearIndex = i;
    }
    sprite->setPalette(*palette, true);
    if (clearIndex >= 0)
      sprite->setTransparentColor(clearIndex);
  }

  LayerImage* layer = new LayerImage(sprite.get());
  sprite->folder()->addLayer(layer);
  sprite->setTotalFrames(frame_t(source.frames.size()));

  for (frame_t frame(0); frame < frame_t(source.frames.size()); ++frame)
  {
    ApngFrame& input = source.frames[frame];
    ImageRef image(Image::create(format, source.width, source.height));
    const uint8_t* src = input.pixels.data();
    for (int y = 0; y < source.height; ++y)
    {
      for (int x = 0; x < source.width; ++x, src += source.bytesPerPixel())
      {
        const color_t color = format == IMAGE_RGB         ? rgba(src[0], src[1], src[2], src[3])
                              : format == IMAGE_GRAYSCALE ? graya(src[0], src[1])
                                                          : src[0];
        put_pixel(image.get(), x, y, color);
      }
    }
    layer->addCel(std::make_shared<Cel>(frame, image));
    if (source.animated)
      sprite->setFrameDuration(frame, input.duration);
    input.pixels = std::vector<uint8_t>(); // Release the memory

    fop->setProgress(double(frame + 1) / double(source.frames.size()));
  }

  if (source.opaque)
    layer->configureAsBackground();

  fop->createDocument(sprite.get());
  sprite.release();

  if (source.animated)
    fop->document()->setFormatOptions(base::SharedPtr<FormatOptions>(new ApngOptions(source.plays)));
  return true;
}

void show_apng_load_warnings(FileOp* fop)
{
  // A null context means nobody asked for this file (e.g. a thumbnail).
  if (!fop->context())
    return;

  Console console(fop->context());
  const std::string name = base::get_file_name(fop->filename());
  for (const std::string& warning : fop->warnings())
  {
    console.warning("%s: %s", name.c_str(), warning.c_str());
    if (App::hasGui())
      ui::Alert::show("%s<<%s<<%s||%s", i18n("Warning").c_str(), name.c_str(), warning.c_str(),
                      i18n("OK", "&OK").c_str());
  }
}

FileFormat* choose_png_save_format(FileOp* fop, FileFormat* png)
{
  if (fop->document()->sprite()->totalFrames() <= 1)
    return png;

  FileFormat* apng = FileFormatsManager::instance()->getFileFormatByExtension("apng");
  ApngOptions* options = document_options(fop);

  // Non-interactive mode (headless runs have a UI but no human)
  if (!fop->context() || !App::hasGui())
    return options ? apng : png;

  try
  {
    bool animated = (options != nullptr);
    int plays = (options ? options->plays() : default_plays());
    if (!ask_apng_options(&animated, plays))
      return nullptr;

    // The document is changed only once the whole operation is confirmed.
    if (animated)
      fop->chooseFormatOptions(base::SharedPtr<FormatOptions>(new ApngOptions(plays)));
    else if (options)
      fop->forgetFormatOptions();
    return animated ? apng : png;
  }
  catch (std::exception& e)
  {
    Console::showException(e);
    return nullptr;
  }
}

base::SharedPtr<FormatOptions> ApngFormat::onGetFormatOptions(FileOp* fop)
{
  // Already chosen by choose_png_save_format()
  if (fop->sequenceGetFormatOptions())
    return fop->sequenceGetFormatOptions();

  ApngOptions* current = document_options(fop);
  const bool ask = fop->context() && App::hasGui() && fop->document()->sprite()->totalFrames() > 1;
  int plays = (current ? current->plays() : ask ? default_plays() : 0);

  if (ask)
  {
    try
    {
      if (!ask_apng_options(nullptr, plays))
        return base::SharedPtr<FormatOptions>();
    }
    catch (std::exception& e)
    {
      Console::showException(e);
      return base::SharedPtr<FormatOptions>();
    }
  }
  return base::SharedPtr<FormatOptions>(new ApngOptions(plays));
}

bool ApngFormat::onSave(FileOp* fop)
{
  const Sprite* sprite = fop->document()->sprite();
  const frame_t nframes = sprite->totalFrames();
  const PixelFormat format = sprite->pixelFormat();
  const bool convertToRgb = (format == IMAGE_INDEXED && palette_changes(sprite));

  // Don't write what we couldn't load back.
  if (nframes > 1 && uint64_t(sprite->width()) * sprite->height() * nframes > kMaxApngPixels)
  {
    fop->setError("%s\n", i18n("The animation is too large for APNG, reduce its size or number of frames.").c_str());
    return false;
  }

  const Layer* background = sprite->backgroundLayer();
  const int maskIndex = (background && background->isVisible() ? -1 : int(sprite->transparentColor()));

  int colorType = PNG_COLOR_TYPE_PALETTE;
  if (format == IMAGE_RGB)
    colorType = sprite->needAlpha() ? PNG_COLOR_TYPE_RGB_ALPHA : PNG_COLOR_TYPE_RGB;
  else if (format == IMAGE_GRAYSCALE)
    colorType = sprite->needAlpha() ? PNG_COLOR_TYPE_GRAY_ALPHA : PNG_COLOR_TYPE_GRAY;
  else if (convertToRgb)
    colorType = PNG_COLOR_TYPE_RGB_ALPHA;

  std::vector<png_color> palette;
  std::vector<png_byte> trans;
  if (colorType == PNG_COLOR_TYPE_PALETTE)
  {
    const Palette* source = sprite->palette(frame_t(0));
    const int size = MID(1, source->size(), PNG_MAX_PALETTE_LENGTH);
    for (int i = 0; i < size; ++i)
    {
      const color_t c = source->getEntry(i);
      palette.push_back({png_byte(rgba_getr(c)), png_byte(rgba_getg(c)), png_byte(rgba_getb(c))});
      trans.push_back(i == maskIndex ? 0 : png_byte(rgba_geta(c)));
    }
  }

  render::Render render;
  auto renderFrame = [&](frame_t frame) -> ImageRef
  {
    ImageRef image(Image::create(format, sprite->width(), sprite->height()));
    render.renderSprite(image.get(), sprite, frame);
    if (!convertToRgb)
      return image;

    ImageRef rgbImage(Image::create(IMAGE_RGB, sprite->width(), sprite->height()));
    const Palette* framePalette = sprite->palette(frame);
    for (int y = 0; y < sprite->height(); ++y)
    {
      for (int x = 0; x < sprite->width(); ++x)
      {
        const int index = get_pixel(image.get(), x, y);
        put_pixel(rgbImage.get(), x, y, index == maskIndex ? 0 : framePalette->getEntry(index));
      }
    }
    return rgbImage;
  };

  ChunkWriter writer;

  ImageRef previous;
  std::vector<uint8_t> png;
  uint32_t sequence = 0;
  for (frame_t frame(0); frame < nframes; ++frame)
  {
    ImageRef current = renderFrame(frame);
    const gfx::Rect bounds = previous ? changed_bounds(previous.get(), current.get()) : current->bounds();

    if (!encode_png(current.get(), bounds, colorType, palette, trans, png))
    {
      fop->setError("%s %d\n", i18n("Error encoding frame").c_str(), frame + 1);
      return false;
    }
    const std::vector<PngChunk> chunks = split_chunks(png);

    // The first frame provides the header of the whole file.
    if (frame == 0)
    {
      writer.raw(png.data(), 8);
      for (const PngChunk& chunk : chunks)
      {
        if (std::memcmp(chunk.type, "IDAT", 4) == 0)
          break;

        writer.chunk(std::string((const char*)chunk.type, 4).c_str(), chunk.data, chunk.size);

        // A single frame is saved as a plain PNG.
        if (nframes > 1 && std::memcmp(chunk.type, "IHDR", 4) == 0)
        {
          const int plays = static_cast<ApngOptions*>(fop->sequenceGetFormatOptions().get())->plays();
          uint8_t acTL[8];
          big_endian::write32(&acTL[0], uint32_t(nframes));
          big_endian::write32(&acTL[4], uint32_t(plays));
          writer.chunk("acTL", acTL, sizeof(acTL));
        }
      }
    }

    if (nframes > 1)
    {
      // Every frame replaces its rectangle (APNG_BLEND_OP_SOURCE) over the
      // previous one (APNG_DISPOSE_OP_NONE), which also works when pixels
      // become transparent.
      uint8_t fcTL[26] = {};
      const uint32_t values[5] = {sequence++, uint32_t(bounds.w), uint32_t(bounds.h), uint32_t(bounds.x),
                                  uint32_t(bounds.y)};
      for (int v = 0; v < 5; ++v)
        big_endian::write32(&fcTL[4 * v], values[v]);
      const int duration = MID(0, sprite->frameDuration(frame), 0xffff);
      big_endian::write16(&fcTL[20], uint16_t(duration));
      big_endian::write16(&fcTL[22], 1000);
      writer.chunk("fcTL", fcTL, sizeof(fcTL));
    }

    for (const PngChunk& chunk : chunks)
    {
      if (std::memcmp(chunk.type, "IDAT", 4) != 0)
        continue;

      if (frame == 0)
        writer.chunk("IDAT", chunk.data, chunk.size);
      else
      {
        writer.chunk("fdAT", chunk.data, chunk.size, &sequence);
        ++sequence;
      }
    }

    previous = current;
    fop->setProgress(double(frame + 1) / double(nframes));
    if (fop->isStop())
      return true;
  }

  writer.chunk("IEND", nullptr, 0);
  FileHandle handle(open_file_with_exception(fop->filename(), "wb"));
  const std::vector<uint8_t>& output = writer.output();
  if (std::fwrite(output.data(), 1, output.size(), handle.get()) != output.size() || std::fflush(handle.get()) != 0)
  {
    fop->setError("%s\n", i18n("Error writing the file").c_str());
    return false;
  }
  return true;
}

} // namespace app
