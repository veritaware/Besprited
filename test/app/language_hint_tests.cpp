// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#include "tests.h"

#include "app/modules/i18n.h"
#include "she/common/env_languages.h"

using namespace app;

TEST(MatchLanguage, PicksTheFirstSupportedPreference)
{
  EXPECT_EQ("pl", matchLanguage({"pl", "en"}));
  EXPECT_EQ("en", matchLanguage({"en", "pl"}));
  EXPECT_EQ("de", matchLanguage({"nl", "de"}));
}

TEST(MatchLanguage, MapsIsoCodesToOurIds)
{
  EXPECT_EQ("jp", matchLanguage({"ja"}));
  EXPECT_EQ("kr", matchLanguage({"ko"}));
}

TEST(MatchLanguage, PicksTheChineseVariant)
{
  for (const char* tag : {"zh", "zh_CN", "zh_SG", "zh-Hans", "zh-Hans_TW", "zh_Hans"})
    EXPECT_EQ("zh", matchLanguage({tag})) << tag;
  for (const char* tag : {"zh_TW", "zh_HK", "zh_MO", "zh-Hant", "zh-Hant_CN", "zh_Hant"})
    EXPECT_EQ("zh_TW", matchLanguage({tag})) << tag;
}

TEST(MatchLanguage, IgnoresTheRegionOfOtherLanguages)
{
  EXPECT_EQ("pt", matchLanguage({"pt_BR"}));
  EXPECT_EQ("de", matchLanguage({"de-AT"}));
}

TEST(MatchLanguage, FallsBackToEnglish)
{
  EXPECT_EQ("en", matchLanguage({}));
  EXPECT_EQ("en", matchLanguage({"C", "hi", "ar"}));
}

using Languages = std::vector<std::string>;

TEST(LanguagesFromEnv, FollowsTheLocaleVariablePrecedence)
{
  EXPECT_EQ(Languages{"de_DE"}, she::languages_from_env(nullptr, "de_DE.UTF-8", "fr_FR", "pl_PL"));
  EXPECT_EQ(Languages{"en_US"}, she::languages_from_env(nullptr, "", "en_US.UTF-8", "pl_PL.UTF-8"));
  EXPECT_EQ(Languages{"pl_PL"}, she::languages_from_env(nullptr, nullptr, nullptr, "pl_PL@euro"));
}

TEST(LanguagesFromEnv, LanguageListGoesFirst)
{
  EXPECT_EQ((Languages{"pl", "de_AT", "en_US"}), she::languages_from_env("pl::de_AT", nullptr, nullptr, "en_US"));
}

TEST(LanguagesFromEnv, CLocaleIgnoresTheLanguageList)
{
  EXPECT_EQ(Languages{"en"}, she::languages_from_env("pl", "C.UTF-8", nullptr, "pl_PL"));
}

TEST(LanguagesFromEnv, EmptyWithoutALocale)
{
  EXPECT_TRUE(she::languages_from_env("pl", nullptr, nullptr, "").empty());
}
