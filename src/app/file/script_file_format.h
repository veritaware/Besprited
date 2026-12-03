// LibreSprite | Copyright (C) 2026 LibreSprite contributors
// Besprited   | Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#pragma once

#include "app/file/file_format.h"
#include "delta/JSON.hpp"

#include <atomic>
#include <set>
#include <string>

namespace app
{

// A file format registered at runtime by a script via
// file.registerFormat(). The codec runs in the script: load/save raise
// a format_load/format_save event (with a request id) to the script,
// which replies through the "file" API (file.onLoad/...); the request
// tracking and the watchdog live in script_codec_requests.h.
class ScriptFileFormat : public FileFormat
{
public:
  ScriptFileFormat(const std::string& scriptPath, const std::string& name, const std::string& extensions, bool load,
                   bool save);

  // The canonical path of the script that registered this format
  // (dispatch routes load/save events back to it).
  const std::string& scriptPath() const { return m_scriptPath; }

  // Checks that the script may load/save, asking the user when "prompt".
  // Call it before operating the FileOp. Off the main thread it keeps the
  // last answer. Returns false if the user cancelled the prompt.
  bool authorize(bool load, bool prompt);

protected:
  const char* onGetName() const override { return m_name.c_str(); }
  const char* onGetExtensions() const override { return m_extensions.c_str(); }
  int onGetFlags() const override { return m_flags; }

  bool onLoad(FileOp* fop) override;
  bool onSave(FileOp* fop) override;

private:
  // Raises the codec event and waits for the reply (the "file" API or
  // the watchdog settles it on the main thread).
  JSON::Value dispatchCodec(FileOp* fop, const char* eventName, JSON::Value payload);

  std::string m_scriptPath;
  std::string m_name;
  std::string m_extensions;
  int m_flags;
  // The permissions the script declared when it registered the format.
  std::set<std::string> m_requested;
  // Set by authorize(), read by the (possibly worker thread) codec.
  std::atomic<bool> m_canLoad = false;
  std::atomic<bool> m_canSave = false;
};

} // namespace app
