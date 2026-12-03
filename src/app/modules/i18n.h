// LibreSprite | Copyright (C) 2024 LibreSprite contributors
// Besprited   | Copyright (C) 2026 Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#pragma once

#include <string>
#include <vector>

namespace app
{
void setLanguage(const std::string& language);
const std::string& getLanguage();
// Returns the first of the given ISO 639 codes that we have a translation
// for, as our language id. Falls back to "en".
std::string matchLanguage(const std::vector<std::string>& preferred);
std::string i18n(const std::string& key, const std::string& src);
inline std::string i18n(const std::string& key)
{
  return i18n(key, key);
}
} // namespace app
