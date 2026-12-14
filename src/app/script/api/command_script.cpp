// LibreSprite | Copyright (C) 2024-2026 LibreSprite contributors
// Besprited   | Copyright (C) 2026      Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

// The `command` object: run app commands by name. Holds a persistent Params
// bag (setParameter/clearParameters) plus one method per registered command
// (named by the command id).

#include "delta/Extension.hpp"
#include "di.hpp"
#include "app/commands/command.h"
#include "app/commands/commands.h"
#include "app/script/script_permissions.h"
#include "app/script/app_scripting.h"
#include "app/commands/params.h"
#include "app/ui_context.h"
#include "app/script/api/script_api_common.h"

#include <string>

class CommandObject
{
public:
  app::Params params;
};

// The permission a script needs to run a command that reads or writes files
// or starts programs (nullptr: no extra permission).
static const char* requiredPermission(const std::string& id)
{
  using P = app::ScriptPermissions;
  for (const char* c : {"SaveFile", "SaveFileAs", "SaveFileCopyAs", "ExportSpriteSheet", "ExportVideo",
                        "RepeatLastExport", "SaveMask", "SavePalette", "InstallScript"})
    if (id == c)
      return P::kFsWrite;
  for (const char* c : {"OpenFile", "LoadMask", "LoadPalette", "ImportSpriteSheet", "RunScript"})
    if (id == c)
      return P::kFsRead;
  for (const char* c : {"OpenWithApp", "OpenInFolder", "OpenScriptsFolder"})
    if (id == c)
      return P::kAppLaunchOther;
  return nullptr;
}

class CommandExtension : public Extension
{
public:
  CommandExtension()
  {
    auto& cls = addClass<void, CommandObject>("Command");
    cls.setConstructor() = []() -> std::shared_ptr<CommandObject> { return std::make_shared<CommandObject>(); };

    // setParameter / clearParameters mutate the persistent bag and return
    // `this` (the same native object) so calls can be chained.
    cls.addMethod("setParameter") = [](CommandObject& self, const std::string& key,
                                       const std::string& value) -> JSON::Value
    {
      self.params.set(key.c_str(), value.c_str());
      return JSON::makeNative(script_api::wrapNonOwning(&self));
    };

    cls.addMethod("clearParameters") = [](CommandObject& self) -> JSON::Value
    {
      self.params.clear();
      return JSON::makeNative(script_api::wrapNonOwning(&self));
    };

    // info(name) -> {name, friendlyName, params: [{name, description,
    // required, default?}]}, or null when no command has that id.
    cls.addMethod("info") = [](CommandObject&, const std::string& name) -> JSON::Value
    {
      app::Command* cmd = app::CommandsModule::instance()->getCommandByName(name.c_str());
      if (!cmd)
        return JSON::Value{JSON::Special::Null};
      JSON::Value rsp;
      auto& obj = rsp.object();
      obj["name"] = cmd->id();
      obj["friendlyName"] = cmd->friendlyName();
      auto& arr = obj["params"].array();
      for (const auto& p : cmd->describeParams())
      {
        arr.push_back({});
        auto& entry = arr.back().object();
        entry["name"] = p.name;
        entry["description"] = p.description;
        entry["required"] = p.required;
        if (!p.defaultValue.empty())
          entry["default"] = p.defaultValue;
      }
      return rsp;
    };

    // One method per registered command, named by the command id - except
    // CloseFile/CloseAllFiles/Exit. document.close() (see document_script.cpp)
    // is the sanctioned, script-facing way to close a document: it resolves
    // every live handle by id (ScriptRef), so a stale Layer/Image/Cel handle
    // throws a catchable error instead of dereferencing freed memory (issue
    // #232). Re-exposing the raw commands here is left disabled rather than
    // re-litigated as part of that fix (see issue #219).
    for (auto& cmdPtr : *app::CommandsModule::instance())
    {
      app::Command* cmd = cmdPtr.get();
      std::string id = cmd->id();
      // Exit executes CloseAllFiles internally (cmd_exit.cpp) when there
      // are modified documents, reaching the same UAF class as CloseFile/
      // CloseAllFiles above if the user picks "Don't Save" while a script
      // still holds live wrappers. It also unconditionally dereferences
      // App::instance()->mainWindow(), which is null outside the GUI (e.g.
      // a headless --batch --script run) - a separate crash this same
      // exclusion avoids.
      if (id == "CloseFile" || id == "CloseAllFiles" || id == "Exit")
        continue;

      cls.addMethod(cmd->id()) = [cmd](CommandObject& self, JSON::Value& mapArg) -> JSON::Value
      {
        // Commands that touch files or start programs go through the same
        // script permissions as the dedicated fs/app APIs.
        if (const char* perm = requiredPermission(cmd->id()))
        {
          if (!app::ScriptPermissions::check(perm))
          {
            app::AppScripting::consolePrint(app::ScriptPermissions::denyMessage(perm));
            return JSON::Value{0.0};
          }
        }
        app::UIContext* ctx = app::UIContext::instance();
        if (!ctx)
          return JSON::Value{0.0};
        // Refresh the cached context flags before the pre-check: they are
        // only updated by executeCommand() and the GUI menu paths, so in
        // headless runs they may be stale and reject valid commands.
        ctx->updateFlags();
        if (!cmd->isEnabled(ctx))
          return JSON::Value{0.0};
        if (mapArg.isObject())
        {
          // Transient params: set, execute, then clear so they don't leak.
          for (auto& [k, v] : mapArg.object())
            self.params.set(k.c_str(), v.toString().c_str());
          ctx->executeCommand(cmd, self.params);
          self.params.clear();
        }
        else
        {
          ctx->executeCommand(cmd, self.params);
        }
        return JSON::Value{1.0};
      };
    }
  }

  std::string init(const std::string&, JSON::Value&) override { return "globalThis.command = new Command();"; }
};

static di::provide<Extension, CommandExtension> commandExt{"command"};
