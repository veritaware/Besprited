// Copyright (C) 2026 Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace she
{

// Tags ("pl", "zh_TW") of the message languages requested by the POSIX locale
// variables, with gettext's precedence. Arguments may be null. Returns
// nothing when no locale is set at all.
inline std::vector<std::string> languages_from_env(const char* language, const char* lcAll, const char* lcMessages,
                                                   const char* lang)
{
  std::string_view locale;
  for (const char* value : {lcAll, lcMessages, lang})
  {
    if (value && *value)
    {
      locale = value;
      break;
    }
  }
  if (locale.empty())
    return {};

  // Drop the encoding and modifier, keep the region.
  const auto tag = [](std::string_view name) { return std::string(name.substr(0, name.find_first_of(".@"))); };

  // The "C" locale means untranslated, and makes gettext ignore LANGUAGE.
  if (tag(locale) == "C" || tag(locale) == "POSIX")
    return {"en"};

  std::vector<std::string> result;
  std::string_view list = language ? language : "";
  while (!list.empty())
  {
    const auto colon = list.find(':');
    if (const auto item = list.substr(0, colon); !item.empty())
      result.push_back(tag(item));
    list.remove_prefix(colon == std::string_view::npos ? list.size() : colon + 1);
  }
  result.push_back(tag(locale));
  return result;
}

} // namespace she
