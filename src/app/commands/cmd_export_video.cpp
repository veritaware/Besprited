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
#include "app/context.h"
#include "app/context_access.h"
#include "app/document.h"
#include "app/file_selector.h"
#include "app/job.h"
#include "app/modules/editors.h"
#include "app/modules/i18n.h"
#include "app/pref/preferences.h"
#include "app/ui/color_button.h"
#include "app/ui/editor/editor.h"
#include "app/ui/status_bar.h"
#include "app/video_export.h"
#include "base/bind.h"
#include "base/fs.h"
#include "base/mem_utils.h"
#include "base/path.h"
#include "base/string.h"
#include "doc/frame_tag.h"
#include "doc/sprite.h"
#include "ui/ui.h"

#include "export_video.xml.h"
#include "ffmpeg_missing.xml.h"

#include <atomic>
#include <memory>
#include <optional>
#include <stdexcept>
#include <thread>

namespace app
{

using namespace ui;

namespace
{

const char* kAllFrames = "";
const char* kSelectedFrames = "**selected-frames**";

std::string replace_extension(const std::string& filename, video::Format format)
{
  return base::join_path(base::get_file_path(filename), base::get_file_title(filename)) +
         (format == video::Format::WEBM ? ".webm" : ".mp4");
}

doc::color_t to_rgb(const app::Color& color)
{
  return doc::rgba(color.getRed(), color.getGreen(), color.getBlue(), 255);
}

// Fills the frame range of the options from the given tag or, without one,
// from a tag name, "" (all frames) or kSelectedFrames.
void set_frame_range(video::Options& options, const Context* context, const doc::Sprite* sprite,
                     const std::string& frames, const doc::FrameTag* tag)
{
  options.fromFrame = 0;
  options.toFrame = sprite->lastFrame();
  options.aniDir = doc::AniDir::FORWARD;

  if (!tag)
  {
    if (frames == kAllFrames)
      return;

    if (frames == kSelectedFrames)
    {
      const DocumentRange range = context->activeSite().range();
      if (range.enabled())
      {
        options.fromFrame = range.frameBegin();
        options.toFrame = range.frameEnd();
      }
      else if (current_editor)
        options.fromFrame = options.toFrame = current_editor->frame();
      return;
    }

    tag = sprite->frameTags().getByName(frames);
    if (!tag)
      throw std::runtime_error(i18n("There is no frame tag with this name") + ": " + frames);
  }

  options.fromFrame = tag->fromFrame();
  options.toFrame = tag->toFrame();
  options.aniDir = tag->aniDir();
}

bool confirm_overwrite(const std::string& filename)
{
  return !base::is_file(filename) ||
         Alert::show("%s<<%s<<%s||%s||%s", i18n("Export Video").c_str(),
                     i18n("Do you want to overwrite this file?").c_str(), base::get_file_name(filename).c_str(),
                     i18n("Yes", "&Yes").c_str(), i18n("No", "&No").c_str()) == 1;
}

class FfmpegMissingWindow : public app::gen::FfmpegMissing
{
public:
  explicit FfmpegMissingWindow(const std::string& path)
  {
    ffmpegPath()->setText(path);
    browse()->Click.connect(base::Bind<void>(&FfmpegMissingWindow::onBrowse, this));
  }

private:
  void onBrowse()
  {
    const std::string path =
        app::show_file_selector(i18n("Select FFmpeg"), ffmpegPath()->text(), "", FileSelectorType::Open);
    if (!path.empty())
      ffmpegPath()->setText(path);
  }
};

// Returns an empty string if there is no FFmpeg to use.
std::string locate_ffmpeg(bool useUI)
{
  Preferences& pref = Preferences::instance();
  std::string ffmpeg = video::find_ffmpeg(pref.general.ffmpegPath());

  while (ffmpeg.empty() && useUI)
  {
    FfmpegMissingWindow window(pref.general.ffmpegPath());
    window.openWindowInForeground();
    if (window.closer() != window.ok())
      break;

    pref.general.ffmpegPath(window.ffmpegPath()->text());
    pref.save();
    ffmpeg = video::find_ffmpeg(pref.general.ffmpegPath());
  }
  return ffmpeg;
}

enum Encoding
{
  kConstantQuality,
  kTargetBitrate,
  kLossless,
};

// Estimates the size of the video in a background thread.
class SizeEstimator
{
public:
  SizeEstimator(const doc::Sprite* sprite, const std::string& ffmpeg, const video::Options& options)
    : m_thread(
          [this, sprite, ffmpeg, options]
          {
            try
            {
              m_estimate = video::estimate_size(sprite, ffmpeg, options, [this] { return m_cancel.load(); });
            }
            catch (const std::exception&)
            {
              // Shown as an unknown size, the export reports the error
            }
            m_done = true;
          })
  {
  }

  void cancel() { m_cancel = true; }

  // Waits for the thread, so destroy it on the UI thread only once done
  ~SizeEstimator()
  {
    cancel();
    m_thread.join();
  }

  bool done() const { return m_done; }

  // Only valid once done
  const std::optional<video::Estimate>& estimate() const { return m_estimate; }

private:
  std::atomic<bool> m_cancel{false};
  std::atomic<bool> m_done{false};
  std::optional<video::Estimate> m_estimate;
  std::thread m_thread; // Initialized after the members it uses
};

class ExportVideoWindow : public app::gen::ExportVideo
{
public:
  ExportVideoWindow(const Context* context, const Document* doc, const DocumentPreferences& docPref,
                    const std::string& ffmpeg)
    : m_context(context)
    , m_sprite(doc->sprite())
    , m_ffmpeg(ffmpeg)
    , m_estimateTimer(100, this)
    , m_background(new ColorButton(docPref.videoExport.background(), IMAGE_RGB))
  {
    m_filename = docPref.videoExport.filename();
    if (m_filename.empty())
    {
      m_filename = replace_extension(doc->filename(), video::Format::MP4);
      if (base::get_file_path(m_filename).empty())
        m_filename = base::join_path(base::get_user_docs_folder(), m_filename);
    }

    videoFormat()->setSelectedItemIndex(int(video::format_from_filename(m_filename)));

    frames()->addItem(i18n("All frames"));
    m_frameValues.push_back(kAllFrames);
    m_tags.push_back(nullptr);
    frames()->addItem(i18n("Selected frames"));
    m_frameValues.push_back(kSelectedFrames);
    m_tags.push_back(nullptr);
    for (const FrameTag* tag : m_sprite->frameTags())
    {
      frames()->addItem("Tag: " + tag->name());
      m_frameValues.push_back(tag->name());
      m_tags.push_back(tag);
    }
    for (size_t i = 0; i < m_frameValues.size(); ++i)
    {
      if (m_frameValues[i] == docPref.videoExport.frameTag())
      {
        frames()->setSelectedItemIndex(int(i));
        break;
      }
    }

    videoScale()->addItem(i18n("Automatic"));
    for (int i = 1; i <= video::kMaxScale; ++i)
      videoScale()->addItem(std::to_string(i) + "x");
    videoScale()->setSelectedItemIndex(MID(0, docPref.videoExport.scale(), video::kMaxScale));

    loops()->setTextf("%d", docPref.videoExport.loops());
    encoding()->setSelectedItemIndex(docPref.videoExport.lossless()     ? kLossless
                                     : docPref.videoExport.useBitrate() ? kTargetBitrate
                                                                        : kConstantQuality);
    quality()->setValue(MID(1, docPref.videoExport.quality(), 100));
    bitrate()->setTextf("%d", docPref.videoExport.bitrate());
    alpha()->setSelected(docPref.videoExport.alpha());
    backgroundPlaceholder()->addChild(m_background);

    videoFormat()->Change.connect(base::Bind<void>(&ExportVideoWindow::onFormatChange, this));
    videoScale()->Change.connect(base::Bind<void>(&ExportVideoWindow::updateWidgets, this));
    alpha()->Click.connect(base::Bind<void>(&ExportVideoWindow::updateWidgets, this));
    encoding()->Change.connect(base::Bind<void>(&ExportVideoWindow::updateWidgets, this));
    frames()->Change.connect(base::Bind<void>(&ExportVideoWindow::requestEstimate, this));
    quality()->Change.connect(base::Bind<void>(&ExportVideoWindow::requestEstimate, this));
    bitrate()->Change.connect(base::Bind<void>(&ExportVideoWindow::requestEstimate, this));
    loops()->Change.connect(base::Bind<void>(&ExportVideoWindow::requestEstimate, this));
    m_background->Change.connect(base::Bind<void>(&ExportVideoWindow::requestEstimate, this));
    m_estimateTimer.Tick.connect(base::Bind<void>(&ExportVideoWindow::onEstimateTick, this));
    outputFile()->Click.connect(base::Bind<void>(&ExportVideoWindow::onOutputFile, this));
    exportButton()->Click.connect(base::Bind<void>(&ExportVideoWindow::onExport, this));

    updateWidgets();
  }

  bool ok() const { return closer() == exportButton(); }

  std::string filenameValue() const { return m_filename; }
  std::string framesValue() const { return m_frameValues[frames()->getSelectedItemIndex()]; }
  const doc::FrameTag* tagValue() const { return m_tags[frames()->getSelectedItemIndex()]; }
  int scaleValue() const { return videoScale()->getSelectedItemIndex(); }
  int loopsValue() const { return MID(1, loops()->textInt(), video::kMaxLoops); }
  bool losslessValue() const { return encoding()->getSelectedItemIndex() == kLossless; }
  bool useBitrateValue() const { return encoding()->getSelectedItemIndex() == kTargetBitrate; }
  int qualityValue() const { return quality()->getValue(); }
  int bitrateValue() const
  {
    const int value = bitrate()->textInt();
    return value > 0 ? MID(video::kMinBitrate, value, video::kMaxBitrate) : video::kDefaultBitrate;
  }
  bool alphaValue() const { return alpha()->isSelected(); }
  app::Color backgroundValue() const { return m_background->getColor(); }

  // The settings of the video, without the filename
  video::Options options() const
  {
    video::Options options;
    options.format = formatValue();
    options.scale = scaleValue();
    options.loops = loopsValue();
    options.quality = qualityValue();
    options.bitrate = useBitrateValue() ? bitrateValue() : 0;
    options.lossless = losslessValue();
    options.alpha = alphaValue();
    options.background = to_rgb(backgroundValue());
    set_frame_range(options, m_context, m_sprite, framesValue(), tagValue());
    return options;
  }

private:
  video::Format formatValue() const { return video::Format(videoFormat()->getSelectedItemIndex()); }

  void onFormatChange()
  {
    m_filename = replace_extension(m_filename, formatValue());
    m_askOverwrite = true;
    updateWidgets();
  }

  void onOutputFile()
  {
    std::string filename =
        app::show_file_selector(i18n("Export Video"), m_filename, "mp4,webm", FileSelectorType::Save);
    if (filename.empty())
      return;

    const std::string extension = base::string_to_lower(base::get_file_extension(filename));
    const bool known = (extension == "mp4" || extension == "webm");
    if (known)
      videoFormat()->setSelectedItemIndex(int(video::format_from_filename(filename)));
    else
      filename = replace_extension(filename, formatValue());

    m_filename = filename;
    m_askOverwrite = !known; // Otherwise the file selector already asked
    updateWidgets();
  }

  void onExport()
  {
    if (!m_askOverwrite || confirm_overwrite(m_filename))
      closeWindow(exportButton());
  }

  void updateWidgets()
  {
    const bool webm = (formatValue() == video::Format::WEBM);
    const bool background = !(webm && alphaValue());

    alpha()->setVisible(webm);
    losslessSpacer()->setVisible(losslessValue());
    losslessHint()->setVisible(losslessValue());
    qualityLabel()->setVisible(encoding()->getSelectedItemIndex() == kConstantQuality);
    quality()->setVisible(encoding()->getSelectedItemIndex() == kConstantQuality);
    bitrateLabel()->setVisible(useBitrateValue());
    bitrate()->setVisible(useBitrateValue());
    backgroundLabel()->setVisible(background);
    backgroundPlaceholder()->setVisible(background);

    const gfx::Size size(m_sprite->width(), m_sprite->height());
    const int scale = video::resolve_scale(size, scaleValue(), formatValue());
    videoSize()->setTextf("%dx%d", size.w * scale, size.h * scale);
    outputFile()->setText(base::get_file_name(m_filename));
    requestEstimate();

    moveWindow(gfx::Rect(origin(), sizeHint()));
    layout();
    invalidate();
  }

  // Waits for the settings to stop changing before estimating again
  void requestEstimate()
  {
    // The old estimate is dropped once its thread ends, joining it now could freeze the dialog
    if (m_estimator)
      m_estimator->cancel();
    estimatedSize()->setText(i18n("Estimating..."));
    m_ticksToEstimate = 4;
    m_estimateTimer.start();
  }

  void onEstimateTick()
  {
    const bool outdated = (m_ticksToEstimate > 0);
    if (outdated)
      --m_ticksToEstimate;

    if (m_estimator)
    {
      if (!m_estimator->done())
        return;

      if (!outdated)
      {
        const auto& estimate = m_estimator->estimate();
        estimatedSize()->setText(!estimate ? i18n("Unknown")
                                           : (estimate->exact ? "" : "~") +
                                                 base::get_pretty_memory_size(std::size_t(estimate->bytes)));
        m_estimateTimer.stop();
      }
      m_estimator.reset();
    }
    else if (m_ticksToEstimate == 0)
      m_estimator = std::make_unique<SizeEstimator>(m_sprite, m_ffmpeg, options());
  }

  const Context* m_context;
  const Sprite* m_sprite;
  std::string m_ffmpeg;
  ui::Timer m_estimateTimer;
  int m_ticksToEstimate = 0;
  std::unique_ptr<SizeEstimator> m_estimator;
  ColorButton* m_background;
  std::string m_filename;
  std::vector<std::string> m_frameValues;
  std::vector<const doc::FrameTag*> m_tags;
  bool m_askOverwrite = true;
};

class ExportVideoJob : public Job
{
public:
  ExportVideoJob(const doc::Sprite* sprite, const std::string& ffmpeg, const video::Options& options)
    : Job(i18n("Export Video"))
    , m_sprite(sprite)
    , m_ffmpeg(ffmpeg)
    , m_options(options)
  {
  }

  // Errors are reported by Job itself in the GUI.
  bool run()
  {
    startJob();
    waitJob();
    return m_done;
  }

private:
  void onJob() override
  {
    m_done = video::export_video(m_sprite, m_ffmpeg, m_options,
                                 {[this](double value) { jobProgress(value); }, [this] { return isCanceled(); }});
  }

  const doc::Sprite* m_sprite;
  std::string m_ffmpeg;
  video::Options m_options;
  bool m_done = false;
};

class ExportVideoCommand : public Command
{
public:
  ExportVideoCommand()
    : Command("ExportVideo", "Export Video", CmdRecordableFlag)
  {
  }

protected:
  void onLoadParams(const Params& params) override { m_params = params; }
  std::vector<CommandParamInfo> onDescribeParams() const override;
  bool onEnabled(Context* context) override { return context->checkFlags(ContextFlags::ActiveDocumentIsReadable); }
  void onExecute(Context* context) override;

private:
  Params m_params;
};

std::vector<CommandParamInfo> ExportVideoCommand::onDescribeParams() const
{
  return {
      {param::kUi, "Show the export dialog (1 or 0).", false, "1"},
      {param::kFilename, "Output .mp4 or .webm file, required without the dialog.", false, ""},
      {param::kFrameTag, "Name of the frame tag to export, or all frames.", false, ""},
      {param::kScale, "Integer scale factor from 1 to 16, or 0 for automatic.", false, "0"},
      {param::kLoops, "Number of times the animation is repeated.", false, "1"},
      {param::kQuality, "Quality from 1 to 100.", false, "75"},
      {param::kBitrate, "Target bitrate in kbit/s, instead of the constant quality.", false, "0"},
      {param::kLossless, "Encode without loss (1 or 0).", false, "0"},
      {param::kAlpha, "Keep the transparency, WebM only (1 or 0).", false, "0"},
      {param::kAskOverwrite, "Without the dialog, ask before overwriting the file (1 or 0).", false, "1"},
  };
}

void ExportVideoCommand::onExecute(Context* context)
{
  const bool gui = App::instance()->isGui();
  const bool useUI = gui && (!m_params.has_param(param::kUi) || m_params.get_as<bool>(param::kUi));
  const ContextReader reader(context);
  const Document* document = reader.document();
  const doc::Sprite* sprite = document->sprite();
  DocumentPreferences& docPref = Preferences::instance().document(document);

  const std::string ffmpeg = locate_ffmpeg(useUI);
  if (ffmpeg.empty())
  {
    if (useUI)
      return;
    throw std::runtime_error(i18n("Video export needs FFmpeg, which was not found."));
  }

  video::Options options;

  if (useUI)
  {
    ExportVideoWindow window(context, document, docPref, ffmpeg);
    window.openWindowInForeground();
    if (!window.ok())
      return;

    docPref.videoExport.filename(window.filenameValue());
    docPref.videoExport.frameTag(window.framesValue());
    docPref.videoExport.scale(window.scaleValue());
    docPref.videoExport.loops(window.loopsValue());
    docPref.videoExport.lossless(window.losslessValue());
    docPref.videoExport.quality(window.qualityValue());
    docPref.videoExport.useBitrate(window.useBitrateValue());
    docPref.videoExport.bitrate(window.bitrateValue());
    docPref.videoExport.alpha(window.alphaValue());
    docPref.videoExport.background(window.backgroundValue());

    // Default preferences for future sprites
    DocumentPreferences& defPref = Preferences::instance().document(nullptr);
    defPref.videoExport = docPref.videoExport;
    defPref.videoExport.filename.setValueAndDefault("");
    defPref.save();

    options = window.options();
    options.filename = window.filenameValue();
  }
  else
  {
    options.filename = m_params.get(param::kFilename);
    if (options.filename.empty())
      throw std::runtime_error(i18n("Video export needs an output filename"));
    if (m_params.has_param(param::kScale))
      options.scale = m_params.get_as<int>(param::kScale);
    if (m_params.has_param(param::kLoops))
      options.loops = m_params.get_as<int>(param::kLoops);
    if (m_params.has_param(param::kQuality))
      options.quality = m_params.get_as<int>(param::kQuality);
    if (m_params.has_param(param::kBitrate))
      options.bitrate = m_params.get_as<int>(param::kBitrate);
    options.lossless = m_params.get_as<bool>(param::kLossless);
    options.alpha = m_params.get_as<bool>(param::kAlpha);
    options.format = video::format_from_filename(options.filename);
    set_frame_range(options, context, sprite, m_params.get(param::kFrameTag), nullptr);

    if (gui && (!m_params.has_param(param::kAskOverwrite) || m_params.get_as<bool>(param::kAskOverwrite)) &&
        !confirm_overwrite(options.filename))
      return;
  }

  if (gui)
  {
    ExportVideoJob job(sprite, ffmpeg, options);
    if (!job.run())
      return;
  }
  else
    video::export_video(sprite, ffmpeg, options);

  if (StatusBar* statusbar = StatusBar::instance())
    statusbar->showTip(1000, "%s", i18n("Video Exported").c_str());
}

} // namespace

std::unique_ptr<Command> CommandFactory::createExportVideoCommand()
{
  return std::make_unique<ExportVideoCommand>();
}

} // namespace app
