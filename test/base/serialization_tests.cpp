// Copyright (C) 2026 Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#include <gtest/gtest.h>

#include "base/serialization.h"

#include <vector>

using namespace base::serialization;

TEST(Serialization, ReadsFromMemory)
{
  const uint8_t bytes[] = {0x81, 0x02, 0x03, 0xf4};

  EXPECT_EQ(0x8102, big_endian::read16(bytes));
  EXPECT_EQ(0x810203f4u, big_endian::read32(bytes));
  EXPECT_EQ(0x0281, little_endian::read16(bytes));
  EXPECT_EQ(0xf4030281u, little_endian::read32(bytes));
}

TEST(Serialization, WritesBigEndianToMemory)
{
  uint8_t bytes[4] = {};
  big_endian::write32(bytes, 0x810203f4u);
  EXPECT_EQ(0x810203f4u, big_endian::read32(bytes));
  big_endian::write16(bytes, 0xfedc);
  EXPECT_EQ(0xfedc03f4u, big_endian::read32(bytes));

  std::vector<uint8_t> output = {1};
  big_endian::append32(output, 0x810203f4u);
  EXPECT_EQ((std::vector<uint8_t>{1, 0x81, 0x02, 0x03, 0xf4}), output);
}
