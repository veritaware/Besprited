// Aseprite    | Copyright (C) 2015 Gabriel Rauter, David Capello
// LibreSprite | Copyright (C) 2021 LibreSprite contributors
// Besprited   | Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "app/app.h"
#include "app/console.h"
#include "app/context.h"
#include "app/document.h"
#include "app/file/file.h"
#include "app/file/file_format.h"
#include "app/file/format_options.h"
#include "app/file/webp_format.h"
#include "app/file/webp_options.h"
#include "app/ini_file.h"
#include "app/modules/i18n.h"
#include "base/file_handle.h"
#include "base/convert_to.h"
#include "doc/doc.h"
#include "render/render.h"

#include "webp_options.xml.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <map>
#include <memory>

// Include webp libraries
#include <webp/decode.h>
#include <webp/demux.h>
#include <webp/encode.h>
#include <webp/mux.h>

namespace app
{

using namespace base;

class WebPFormat : public FileFormat
{

  const char* onGetName() const override { return "webp"; }
  const char* onGetExtensions() const override { return "webp"; }
  int onGetFlags() const override
  {
    return FILE_SUPPORT_LOAD | FILE_SUPPORT_SAVE | FILE_SUPPORT_RGB | FILE_SUPPORT_RGBA | FILE_SUPPORT_SEQUENCES |
           FILE_SUPPORT_GET_FORMAT_OPTIONS;
  }

  bool onLoad(FileOp* fop) override;
  bool onSave(FileOp* fop) override;
  bool onPostLoad(FileOp* fop) override
  {
    show_load_warnings(fop);
    return true;
  }
  FileFormat* onGetSaveFormat(FileOp* fop) override;

  base::SharedPtr<FormatOptions> onGetFormatOptions(FileOp* fop) override;
};

static FileFormat::Regular<WebPFormat> ff{"webp"};

// Saves all the frames in one file. It isn't registered: WebPFormat chooses it
// for each save operation.
class WebPAnimationFormat : public FileFormat
{
  const char* onGetName() const override { return "webp"; }
  const char* onGetExtensions() const override { return "webp"; }
  int onGetFlags() const override
  {
    return FILE_SUPPORT_SAVE | FILE_SUPPORT_RGB | FILE_SUPPORT_RGBA | FILE_SUPPORT_FRAMES |
           FILE_SUPPORT_PALETTE_WITH_ALPHA | FILE_SUPPORT_GET_FORMAT_OPTIONS;
  }

  bool onLoad(FileOp* fop) override { return false; }
  bool onSave(FileOp* fop) override;

  base::SharedPtr<FormatOptions> onGetFormatOptions(FileOp* fop) override { return fop->sequenceGetFormatOptions(); }
};

const char* getDecoderErrorMessage(VP8StatusCode statusCode)
{
  switch (statusCode)
  {
  case VP8_STATUS_OK:
    return "";
    break;
  case VP8_STATUS_OUT_OF_MEMORY:
    return "out of memory";
    break;
  case VP8_STATUS_INVALID_PARAM:
    return "invalid parameters";
    break;
  case VP8_STATUS_BITSTREAM_ERROR:
    return "bitstream error";
    break;
  case VP8_STATUS_UNSUPPORTED_FEATURE:
    return "unsupported feature";
    break;
  case VP8_STATUS_SUSPENDED:
    return "suspended";
    break;
  case VP8_STATUS_USER_ABORT:
    return "user aborted";
    break;
  case VP8_STATUS_NOT_ENOUGH_DATA:
    return "not enough data";
    break;
  default:
    return "unknown error";
    break;
  }
}

bool is_animated_webp_file(const std::string& filename)
{
  FileHandle handle(open_file(filename, "rb"));
  if (!handle)
    return false;

  uint8_t header[32];
  const size_t size = std::fread(header, 1, sizeof(header), handle.get());
  WebPBitstreamFeatures features;
  return WebPGetFeatures(header, size, &features) == VP8_STATUS_OK && features.has_animation;
}

// Creates the whole document from an animated file. With "firstFrameOnly" it
// gives just the first image of a numbered sequence.
static bool load_animation(FileOp* fop, bool firstFrameOnly)
{
  std::vector<uint8_t> file;
  {
    FileHandle handle(open_file_with_exception(fop->filename(), "rb"));
    uint8_t buffer[65536];
    for (size_t n; (n = std::fread(buffer, 1, sizeof(buffer), handle.get())) > 0;)
      file.insert(file.end(), buffer, buffer + n);
  }

  const WebPData data = {file.data(), file.size()};
  std::unique_ptr<WebPDemuxer, decltype(&WebPDemuxDelete)> demux(WebPDemux(&data), WebPDemuxDelete);
  if (!demux)
  {
    fop->setError("%s\n", i18n("Invalid WebP animation").c_str());
    return false;
  }

  // Checked before the decoder allocates its canvases.
  const uint32_t width = WebPDemuxGetI(demux.get(), WEBP_FF_CANVAS_WIDTH);
  const uint32_t height = WebPDemuxGetI(demux.get(), WEBP_FF_CANVAS_HEIGHT);
  if (width < 1 || height < 1 || width > uint32_t(kMaxFileImageDimension) ||
      height > uint32_t(kMaxFileImageDimension) || uint64_t(width) * height > kMaxWebPPixels)
  {
    fop->setError("%s\n", i18n("Invalid image dimensions").c_str());
    return false;
  }

  uint32_t count = WebPDemuxGetI(demux.get(), WEBP_FF_FRAME_COUNT);
  if (firstFrameOnly || fop->isOneFrame())
    count = std::min(count, 1u);
  else if (count > kMaxWebPFrames || uint64_t(width) * height * count > kMaxWebPPixels)
  {
    fop->addWarning(i18n("The animation is too large, only the first frame was loaded."));
    count = 1;
  }

  WebPAnimDecoderOptions decoderOptions;
  std::unique_ptr<WebPAnimDecoder, decltype(&WebPAnimDecoderDelete)> decoder(nullptr, WebPAnimDecoderDelete);
  if (WebPAnimDecoderOptionsInit(&decoderOptions))
  {
    decoderOptions.color_mode = MODE_RGBA;
    decoder.reset(WebPAnimDecoderNew(&data, &decoderOptions));
  }

  std::vector<ImageRef> images;
  std::vector<int> durations;
  bool lossless = true;
  bool opaque = true;
  while (decoder && images.size() < count && (images.empty() || !fop->isStop()))
  {
    uint8_t* pixels;
    int timestamp;
    if (!WebPAnimDecoderGetNext(decoder.get(), &pixels, &timestamp))
      break;

    WebPIterator iterator;
    if (!WebPDemuxGetFrame(demux.get(), int(images.size()) + 1, &iterator))
      break;
    WebPBitstreamFeatures features;
    if (WebPGetFeatures(iterator.fragment.bytes, iterator.fragment.size, &features) != VP8_STATUS_OK ||
        features.format != 2)
      lossless = false;
    // Players show frames without a duration for a while too.
    durations.push_back(iterator.duration > 0 ? iterator.duration : 100);
    WebPDemuxReleaseIterator(&iterator);

    ImageRef image(Image::create(IMAGE_RGB, width, height));
    for (uint32_t y = 0; y < height; ++y)
    {
      const uint8_t* row = pixels + size_t(y) * width * 4;
      std::memcpy(image->getPixelAddress(0, y), row, size_t(width) * 4);
      for (uint32_t x = 0; opaque && x < width; ++x)
        opaque = (row[4 * x + 3] == 255);
    }
    images.push_back(image);

    fop->setProgress(double(images.size()) / double(count));
  }

  if (images.empty())
  {
    fop->setError("%s\n", i18n("Invalid WebP animation").c_str());
    return false;
  }
  if (images.size() < count && !fop->isStop())
    fop->addWarning(i18n("The animation is damaged, some frames were not loaded."));

  if (firstFrameOnly)
  {
    fop->sequenceSetHasAlpha(!opaque);
    Image* image = fop->sequenceImage(IMAGE_RGB, width, height);
    if (!image)
      return false;
    image->copy(images[0].get(), gfx::Clip(images[0]->bounds()));
    return true;
  }

  auto sprite = std::make_unique<Sprite>(IMAGE_RGB, width, height, 256);
  LayerImage* layer = new LayerImage(sprite.get());
  sprite->folder()->addLayer(layer);
  sprite->setTotalFrames(frame_t(images.size()));
  for (frame_t frame(0); frame < frame_t(images.size()); ++frame)
  {
    layer->addCel(std::make_shared<Cel>(frame, images[frame]));
    sprite->setFrameDuration(frame, durations[frame]);
  }
  if (opaque)
    layer->configureAsBackground();

  fop->createDocument(sprite.get());
  sprite.release();

  base::SharedPtr<WebPOptions> options(new WebPOptions());
  options->setLossless(lossless);
  options->setPlays(int(WebPDemuxGetI(demux.get(), WEBP_FF_LOOP_COUNT)));
  fop->document()->setFormatOptions(options);
  return true;
}

bool WebPFormat::onLoad(FileOp* fop)
{
  if (is_animated_webp_file(fop->filename()))
    return load_animation(fop, fop->isMultiFileSequence());

  FileHandle handle(open_file_with_exception(fop->filename(), "rb"));
  FILE* fp = handle.get();

  long len = 0;
  if (fseek(fp, 0, SEEK_END) == 0)
  {
    len = ftell(fp);
    fseek(fp, 0, SEEK_SET);
  }

  if (len < 4)
  {
    fop->setError("The specified file is not a WebP file\n");
    return false;
  }

  std::vector<uint8_t> buf(len);
  uint8_t* data = &buf.front();

  if (!fread(data, sizeof(uint8_t), len, fp))
  {
    fop->setError("Error moving the whole WebP file to memory\n");
    return false;
  }

  WebPDecoderConfig config;
  if (!WebPInitDecoderConfig(&config))
  {
    fop->setError("WebP decoder cannot load this webp file version\n");
    return false;
  }

  if (WebPGetFeatures(data, len, &config.input) != VP8_STATUS_OK)
  {
    fop->setError("Bad bitstream in WebP file\n");
    return false;
  }

  fop->sequenceSetHasAlpha(config.input.has_alpha != 0);

  Image* image = fop->sequenceImage(IMAGE_RGB, config.input.width, config.input.height);
  if (!image)
    return false;

  config.output.colorspace = MODE_RGBA;
  config.output.u.RGBA.rgba = (uint8_t*)image->getPixelAddress(0, 0);
  config.output.u.RGBA.stride = config.input.width * sizeof(uint32_t);
  config.output.u.RGBA.size =
      static_cast<size_t>(config.input.width) * static_cast<size_t>(config.input.height) * sizeof(uint32_t);
  config.output.is_external_memory = 1;

  WebPIDecoder* idec = WebPIDecode(nullptr, 0, &config);
  if (idec == nullptr)
  {
    fop->setError("Error creating WebP decoder\n");
    return false;
  }

  long bytes_remaining = len;
  long bytes_read = std::max(4l, len / 100l);

  while (bytes_remaining > 0)
  {
    VP8StatusCode status = WebPIAppend(idec, data, bytes_read);
    if (status == VP8_STATUS_OK || status == VP8_STATUS_SUSPENDED)
    {
      bytes_remaining -= bytes_read;
      data += bytes_read;
      if (bytes_remaining < bytes_read)
        bytes_read = bytes_remaining;
      fop->setProgress(1.0f - ((float)std::max(bytes_remaining, 0l) / (float)len));
    }
    else
    {
      fop->setError("Error decoding WebP data: %s\n", getDecoderErrorMessage(status));
      WebPIDelete(idec);
      WebPFreeDecBuffer(&config.output);
      return false;
    }
    if (fop->isStop())
      break;
  }

  if (!fop->sequenceGetFormatOptions())
  {
    base::SharedPtr<WebPOptions> webPOptions(new WebPOptions());
    webPOptions->setLossless(std::min(config.input.format - 1, 1));
    webPOptions->setAnimated(!fop->isMultiFileSequence());
    fop->sequenceSetFormatOptions(webPOptions);
  }

  WebPIDelete(idec);
  WebPFreeDecBuffer(&config.output);
  return true;
}

struct WriterData
{
  FILE* fp;
  FileOp* fop;
};

class ScopedWebPPicture
{
public:
  ScopedWebPPicture(WebPPicture& pic)
    : m_pic(pic)
  {
  }
  ~ScopedWebPPicture() { WebPPictureFree(&m_pic); }

private:
  WebPPicture& m_pic;
};

const char* getEncoderErrorMessage(WebPEncodingError errorCode)
{
  switch (errorCode)
  {
  case VP8_ENC_OK:
    return "";
    break;
  case VP8_ENC_ERROR_OUT_OF_MEMORY:
    return "memory error allocating objects";
    break;
  case VP8_ENC_ERROR_BITSTREAM_OUT_OF_MEMORY:
    return "memory error while flushing bits";
    break;
  case VP8_ENC_ERROR_NULL_PARAMETER:
    return "a pointer parameter is nullptr";
    break;
  case VP8_ENC_ERROR_INVALID_CONFIGURATION:
    return "configuration is invalid";
    break;
  case VP8_ENC_ERROR_BAD_DIMENSION:
    return "picture has invalid width/height";
    break;
  case VP8_ENC_ERROR_PARTITION0_OVERFLOW:
    return "partition is bigger than 512k";
    break;
  case VP8_ENC_ERROR_PARTITION_OVERFLOW:
    return "partition is bigger than 16M";
    break;
  case VP8_ENC_ERROR_BAD_WRITE:
    return "error while flushing bytes";
    break;
  case VP8_ENC_ERROR_FILE_TOO_BIG:
    return "file is bigger than 4G";
    break;
  case VP8_ENC_ERROR_USER_ABORT:
    return "abort request by user";
    break;
  case VP8_ENC_ERROR_LAST:
    return "abort request by user";
    break;
  default:
    return "";
    break;
  }
}

#if WEBP_ENCODER_ABI_VERSION < 0x0203
#define MAX_LEVEL 9
// Mapping between -z level and -m / -q parameter settings.
static const struct
{
  uint8_t method_;
  uint8_t quality_;
} kLosslessPresets[MAX_LEVEL + 1] = {{0, 0},  {1, 20}, {2, 25}, {3, 30}, {3, 50},
                                     {4, 50}, {4, 75}, {4, 90}, {5, 90}, {6, 100}};
int WebPConfigLosslessPreset(WebPConfig* config, int level)
{
  if (config == nullptr || level < 0 || level > MAX_LEVEL)
    return 0;
  config->lossless = 1;
  config->method = kLosslessPresets[level].method_;
  config->quality = kLosslessPresets[level].quality_;
  return 1;
}
#endif

static int ProgressReport(int percent, const WebPPicture* const pic)
{
  FileOp* fop = ((WriterData*)pic->custom_ptr)->fop;
  fop->setProgress((double)percent / (double)100);
  if (fop->isStop())
    return false;
  else
    return true;
}

static int FileWriter(const uint8_t* data, size_t data_size, const WebPPicture* const pic)
{
  return (data_size ? (fwrite(data, data_size, 1, ((WriterData*)pic->custom_ptr)->fp) == 1) : 1);
}

static bool init_config(FileOp* fop, WebPOptions& options, WebPConfig& config)
{
  if (options.lossless())
  {
    if (!(WebPConfigInit(&config) && WebPConfigLosslessPreset(&config, options.getMethod())))
    {
      fop->setError("Error in WebP configuration\n");
      return false;
    }
    config.image_hint = options.getImageHint();
    config.exact = 1; // Keep the RGB values of transparent pixels
  }
  else
  {
    if (!WebPConfigPreset(&config, options.getImagePreset(), static_cast<float>(options.getQuality())))
    {
      fop->setError("Error in WebP configuration preset\n");
      return false;
    }
  }

  if (!WebPValidateConfig(&config))
  {
    fop->setError("Error validating WebP encoder configuration\n");
    return false;
  }
  return true;
}

static bool check_size(FileOp* fop, int width, int height)
{
  if (width <= WEBP_MAX_DIMENSION && height <= WEBP_MAX_DIMENSION)
    return true;

  fop->setError("WebP format cannot store %dx%d images. The maximum allowed "
                "size is %dx%d\n",
                width, height, WEBP_MAX_DIMENSION, WEBP_MAX_DIMENSION);
  return false;
}

bool WebPFormat::onSave(FileOp* fop)
{
  const Image* image = fop->sequenceImage();
  if (!check_size(fop, image->width(), image->height()))
    return false;

  base::SharedPtr<WebPOptions> webp_options = fop->sequenceGetFormatOptions();

  WebPConfig config;
  if (!init_config(fop, *webp_options, config))
    return false;

  FileHandle handle(open_file_with_exception(fop->filename(), "wb"));
  WriterData wd = {handle.get(), fop};

  WebPPicture pic;
  if (!WebPPictureInit(&pic))
  {
    fop->setError("Error encoding WebP picture, version mismatch\n");
    return false;
  }

  pic.width = image->width();
  pic.height = image->height();
  if (webp_options->lossless())
  {
    pic.use_argb = true;
  }

  if (!WebPPictureAlloc(&pic))
  {
    fop->setError("Not enough memory to allocate a WebP picture\n");
    return false;
  }

  ScopedWebPPicture scopedPic(pic); // Calls WebPPictureFree automatically

  if (!WebPPictureImportRGBA(&pic, (uint8_t*)image->getPixelAddress(0, 0), image->width() * sizeof(uint32_t)))
  {
    fop->setError("Error converting RGBA data into a WebP picture\n");
    return false;
  }

  pic.writer = FileWriter;
  pic.custom_ptr = &wd;
  pic.progress_hook = ProgressReport;

  if (!WebPEncode(&config, &pic))
  {
    fop->setError("Error encoding image into WebP: %s\n", getEncoderErrorMessage(pic.error_code));
    return false;
  }

  return true;
}

// Smallest rectangle containing all the pixels which differ, with the even
// position WebP requires. Frames can't be empty, so equal frames give one pixel.
static gfx::Rect changed_bounds(const Image* previous, const Image* current)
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
  if (x2 < 0)
    return gfx::Rect(0, 0, 1, 1);

  x1 &= ~1;
  y1 &= ~1;
  return gfx::Rect(x1, y1, x2 - x1 + 1, y2 - y1 + 1);
}

// Frames are added one by one with WebPMux because WebPAnimEncoder merges
// identical frames, which would lose frames of the sprite.
bool WebPAnimationFormat::onSave(FileOp* fop)
{
  const Sprite* sprite = fop->document()->sprite();
  const frame_t nframes = sprite->totalFrames();
  const int width = sprite->width(), height = sprite->height();
  if (!check_size(fop, width, height))
    return false;

  // Don't write what we couldn't load back.
  if (uint32_t(nframes) > kMaxWebPFrames || uint64_t(width) * height * nframes > kMaxWebPPixels)
  {
    fop->setError("%s\n", i18n("The animation is too large for WebP, reduce its size or number of frames.").c_str());
    return false;
  }

  base::SharedPtr<WebPOptions> options = fop->sequenceGetFormatOptions();
  WebPConfig config;
  if (!init_config(fop, *options, config))
    return false;

  std::unique_ptr<WebPMux, decltype(&WebPMuxDelete)> mux(WebPMuxNew(), WebPMuxDelete);
  if (!mux || WebPMuxSetCanvasSize(mux.get(), width, height) != WEBP_MUX_OK)
  {
    fop->setError("%s\n", i18n("Error encoding the WebP animation").c_str());
    return false;
  }

  render::Render render;
  ImageRef previous;
  for (frame_t frame(0); frame < nframes; ++frame)
  {
    ImageRef current(Image::create(IMAGE_RGB, width, height));
    render.renderSprite(current.get(), sprite, frame);
    const gfx::Rect bounds = previous ? changed_bounds(previous.get(), current.get()) : current->bounds();

    WebPPicture pic;
    if (!WebPPictureInit(&pic))
    {
      fop->setError("Error encoding WebP picture, version mismatch\n");
      return false;
    }
    ScopedWebPPicture scopedPic(pic);
    pic.width = bounds.w;
    pic.height = bounds.h;
    pic.use_argb = options->lossless();

    WebPMemoryWriter writer;
    WebPMemoryWriterInit(&writer);
    std::unique_ptr<WebPMemoryWriter, decltype(&WebPMemoryWriterClear)> scopedWriter(&writer, WebPMemoryWriterClear);
    pic.writer = WebPMemoryWrite;
    pic.custom_ptr = &writer;

    if (!WebPPictureImportRGBA(&pic, (const uint8_t*)current->getPixelAddress(bounds.x, bounds.y),
                               current->getRowStrideSize()) ||
        !WebPEncode(&config, &pic))
    {
      fop->setError("%s %d: %s\n", i18n("Error encoding frame").c_str(), frame + 1,
                    getEncoderErrorMessage(pic.error_code));
      return false;
    }

    // Every frame replaces its rectangle over the previous one, which also
    // works when pixels become transparent.
    WebPMuxFrameInfo info = {};
    info.bitstream = {writer.mem, writer.size};
    info.id = WEBP_CHUNK_ANMF;
    info.x_offset = bounds.x;
    info.y_offset = bounds.y;
    info.duration = sprite->frameDuration(frame);
    info.dispose_method = WEBP_MUX_DISPOSE_NONE;
    info.blend_method = WEBP_MUX_NO_BLEND;
    if (WebPMuxPushFrame(mux.get(), &info, 1) != WEBP_MUX_OK)
    {
      fop->setError("%s\n", i18n("Error encoding the WebP animation").c_str());
      return false;
    }

    previous = current;
    fop->setProgress(double(frame + 1) / double(nframes));
    if (fop->isStop())
      return true;
  }

  // The file is built in memory, so a cancelled or failed save doesn't
  // destroy the existing one.
  const WebPMuxAnimParams params = {0, options->plays()};
  WebPData output;
  WebPDataInit(&output);
  std::unique_ptr<WebPData, decltype(&WebPDataClear)> scopedOutput(&output, WebPDataClear);
  if (WebPMuxSetAnimationParams(mux.get(), &params) != WEBP_MUX_OK ||
      WebPMuxAssemble(mux.get(), &output) != WEBP_MUX_OK)
  {
    fop->setError("%s\n", i18n("Error encoding the WebP animation").c_str());
    return false;
  }

  FileHandle handle(open_file_with_exception(fop->filename(), "wb"));
  if (std::fwrite(output.bytes, 1, output.size, handle.get()) != output.size || std::fflush(handle.get()) != 0)
  {
    fop->setError("%s\n", i18n("Error writing the file").c_str());
    return false;
  }
  return true;
}

// A copy of the document's options, so they aren't modified until the save
// operation is confirmed.
static base::SharedPtr<WebPOptions> copy_options(FileOp* fop)
{
  auto current = dynamic_cast<WebPOptions*>(fop->document()->getFormatOptions().get());
  return base::SharedPtr<WebPOptions>(current ? new WebPOptions(*current) : new WebPOptions());
}

// Shows the WebP configuration dialog. Returns false if the user cancelled.
static bool ask_options(FileOp* fop, WebPOptions& options, bool chooseAnimation)
{
  try
  {
    // Configuration parameters
    options.setQuality(get_config_int("WEBP", "Quality", options.getQuality()));
    options.setMethod(get_config_int("WEBP", "Compression", options.getMethod()));
    options.setImageHint(get_config_int("WEBP", "ImageHint", options.getImageHint()));
    options.setImagePreset(get_config_int("WEBP", "ImagePreset", options.getImagePreset()));
    // A loaded animation keeps its own loop setting.
    if (!options.hasPlays())
      options.setPlays(get_config_bool("WEBP", "Loop", true) ? 0 : 1);

    // Load the window to ask to the user the WebP options he wants.
    app::gen::WebpOptions win;
    win.animation()->setVisible(chooseAnimation);
    win.animated()->setSelected(options.animated());
    win.sequence()->setSelected(!options.animated());
    win.loop()->setSelected(options.plays() == 0);
    win.lossless()->setSelected(options.lossless());
    win.lossy()->setSelected(!options.lossless());
    win.quality()->setValue(static_cast<int>(options.getQuality()));
    win.compression()->setValue(options.getMethod());
    win.imageHint()->setSelectedItemIndex(options.getImageHint());
    win.imagePreset()->setSelectedItemIndex(options.getImagePreset());

    win.openWindowInForeground();

    if (win.closer() != win.ok())
      return false;

    options.setQuality(win.quality()->getValue());
    options.setMethod(win.compression()->getValue());
    options.setLossless(win.lossless()->isSelected());
    options.setImageHint(base::convert_to<int>(win.imageHint()->getValue()));
    options.setImagePreset(base::convert_to<int>(win.imagePreset()->getValue()));

    set_config_int("WEBP", "Quality", options.getQuality());
    set_config_int("WEBP", "Compression", options.getMethod());
    set_config_int("WEBP", "ImageHint", options.getImageHint());
    set_config_int("WEBP", "ImagePreset", options.getImagePreset());

    if (chooseAnimation)
    {
      options.setAnimated(win.animated()->isSelected());
      set_config_bool("WEBP", "Loop", win.loop()->isSelected());
      // Keep the number of plays of a loaded file.
      options.setPlays(win.loop()->isSelected() ? 0 : std::max(options.plays(), 1));
    }
    return true;
  }
  catch (std::exception& e)
  {
    Console::showException(e);
    return false;
  }
}

FileFormat* WebPFormat::onGetSaveFormat(FileOp* fop)
{
  static WebPAnimationFormat animation;

  const Sprite* sprite = fop->document()->sprite();
  if (sprite->totalFrames() <= 1 || sprite->pixelFormat() != IMAGE_RGB)
    return this;

  base::SharedPtr<WebPOptions> options = copy_options(fop);

  // Non-interactive mode (headless runs have a UI but no human)
  if (fop->context() && App::hasGui())
  {
    if (!ask_options(fop, *options, true))
      return nullptr;
  }

  fop->chooseFormatOptions(options);
  if (options->animated())
    return &animation;
  return this;
}

base::SharedPtr<FormatOptions> WebPFormat::onGetFormatOptions(FileOp* fop)
{
  // Already chosen by onGetSaveFormat()
  if (fop->sequenceGetFormatOptions())
    return fop->sequenceGetFormatOptions();

  base::SharedPtr<WebPOptions> options = copy_options(fop);
  if (fop->context() && App::hasGui() && !ask_options(fop, *options, false))
    return base::SharedPtr<FormatOptions>();
  return options;
}

} // namespace app
