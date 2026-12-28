// LibreSprite | Copyright (C) 2024 LibreSprite contributors
// Besprited   | Copyright (C) 2026 Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#include "app/pref/preferences.h"
#include "app/resource_finder.h"
#include "base/file_handle.h"
#include <cstdint>
#include <iostream>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace app
{
namespace
{
std::string language;
bool languageLoaded = false;
std::unordered_map<std::string, std::string> translations;
std::unordered_set<std::string> languageMissing;
// File operations and thumbnails translate their messages in worker threads
std::mutex mutex;
} // namespace

void loadLanguage(const std::string& language)
{
  languageLoaded = true;
  translations.clear();

  base::FileHandle file;

  app::ResourceFinder rf;
  rf.includeDataDir(("languages/" + language + ".json").c_str());
  if (rf.findFirst())
    file = base::open_file(rf.filename().c_str(), "rb");

  if (!file)
  {
    std::cout << "Could not load translations for language: " << language << '\n';
    return;
  }

  enum class State : std::uint8_t
  {
    start,
    KeyOrClose,
    InString,
    AfterKey,
    BeforeValue,
    AfterValue,
  } state = State::start;
  State nextState;

  char ch;
  std::string acc, key;
  bool escape = false;

  while (fread(&ch, 1, 1, file.get()))
  {
    switch (state)
    {
    case State::start:
      if (ch <= ' ')
        continue;
      if (ch == '{')
      {
        state = State::KeyOrClose;
        continue;
      }
      std::cout << "Unexpected character: " << ch << '\n';
      return;

    case State::KeyOrClose:
      if (ch <= ' ' || ch == ',')
        continue;
      if (ch == '"')
      {
        state = State::InString;
        nextState = State::AfterKey;
        continue;
      }
      if (ch == '}')
        return;
      std::cout << "Unexpected character: " << ch << '\n';
      return;

    case State::InString:
      if (escape)
      {
        escape = false;
        switch (ch)
        {
        case 'n':
          acc += '\n';
          break;
        case 't':
          acc += '\t';
          break;
        case '"':
          acc += '"';
          break;
        case '\\':
          acc += '\\';
          break;
        default:
          acc += ch;
          break;
        }
        continue;
      }
      escape = ch == '\\';
      if (escape)
        continue;
      if (ch == '"')
      {
        state = nextState;
        continue;
      }
      acc += ch;
      continue;

    case State::AfterKey:
      if (ch <= ' ')
        continue;
      if (ch == ':')
      {
        key = acc;
        acc.clear();
        state = State::BeforeValue;
        continue;
      }
      std::cout << "Unexpected character: " << ch << '\n';
      return;

    case State::BeforeValue:
      if (ch <= ' ')
        continue;
      if (ch == '"')
      {
        state = State::InString;
        nextState = State::AfterValue;
        continue;
      }
      std::cout << "Unexpected character: " << ch << '\n';
      return;

    case State::AfterValue:
      translations[key] = acc;
      acc.clear();
      state = State::KeyOrClose;
      break;
    }
  }
}

std::string i18n(const std::string& key, const std::string& src)
{
  if (key.empty())
    return src;
  std::lock_guard lock(mutex);
  if (!languageLoaded)
  {
    // E.g. tests of code which can run without the application
    if (!app::Preferences::hasInstance())
      return src;

    language = app::Preferences::instance().general.language();
    loadLanguage(language);
  }
  auto it = translations.find(key);
  if (it != translations.end())
    return it->second;
#ifdef _DEBUG
  if (!languageMissing.contains(key))
  {
    std::cout << "\"" << key << "\" : \"" << src << "\"," << '\n';
    languageMissing.insert(key);
  }
#endif
  return src;
}

void setLanguage(const std::string& language)
{
  std::lock_guard lock(mutex);
  app::language = language;
  languageLoaded = false;
  languageMissing.clear();
}

const std::string& getLanguage()
{
  return language;
}

// Traditional or Simplified, going by the script and then by the region.
static const char* matchChinese(std::string_view subtags)
{
  const auto has = [subtags](std::string_view subtag) { return subtags.find(subtag) != std::string_view::npos; };
  if (has("Hant"))
    return "zh_TW";
  if (has("Hans"))
    return "zh";
  return (has("TW") || has("HK") || has("MO")) ? "zh_TW" : "zh";
}

std::string matchLanguage(const std::vector<std::string>& preferred)
{
  // ISO 639 code -> language id. Keep in sync with the options.xml list.
  static const std::unordered_map<std::string, std::string> ids = {
      {"de", "de"}, {"en", "en"}, {"es", "es"}, {"fr", "fr"}, {"id", "id"}, {"it", "it"},
      {"ja", "jp"}, {"ko", "kr"}, {"pl", "pl"}, {"pt", "pt"}, {"ru", "ru"},
  };

  for (const auto& tag : preferred)
  {
    const auto end = tag.find_first_of("_-");
    const std::string code = tag.substr(0, end);
    if (code == "zh")
      return matchChinese(std::string_view(tag).substr(code.size()));

    auto it = ids.find(code);
    if (it != ids.end())
      return it->second;
  }
  return "en";
}
} // namespace app
