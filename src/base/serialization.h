// Base Library
// Aseprite  | Copyright (C) 2001-2016 David Capello
// Besprited | Copyright (C) 2026      Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#pragma once

#include "base/ints.h"
#include <iosfwd>
#include <vector>

namespace base
{
namespace serialization
{

std::ostream& write8(std::ostream& os, uint8_t byte);
uint8_t read8(std::istream& is);

namespace little_endian
{

std::ostream& write16(std::ostream& os, uint16_t word);
std::ostream& write32(std::ostream& os, uint32_t dword);
uint16_t read16(std::istream& is);
uint32_t read32(std::istream& is);

// In-memory versions; "p" must have room for the whole value.
inline uint16_t read16(const uint8_t* p)
{
  return uint16_t(p[0] | (p[1] << 8));
}

inline uint32_t read32(const uint8_t* p)
{
  return uint32_t(read16(p)) | (uint32_t(read16(p + 2)) << 16);
}

} // namespace little_endian

namespace big_endian
{

std::ostream& write16(std::ostream& os, uint16_t word);
std::ostream& write32(std::ostream& os, uint32_t dword);
uint16_t read16(std::istream& is);
uint32_t read32(std::istream& is);

// In-memory versions; "p" must have room for the whole value.
inline uint16_t read16(const uint8_t* p)
{
  return uint16_t((p[0] << 8) | p[1]);
}

inline uint32_t read32(const uint8_t* p)
{
  return (uint32_t(read16(p)) << 16) | uint32_t(read16(p + 2));
}

inline void write16(uint8_t* p, uint16_t word)
{
  p[0] = uint8_t(word >> 8);
  p[1] = uint8_t(word);
}

inline void write32(uint8_t* p, uint32_t dword)
{
  write16(p, uint16_t(dword >> 16));
  write16(p + 2, uint16_t(dword));
}

inline void append32(std::vector<uint8_t>& output, uint32_t dword)
{
  uint8_t bytes[4];
  write32(bytes, dword);
  output.insert(output.end(), bytes, bytes + 4);
}

} // namespace big_endian

} // namespace serialization
} // namespace base
