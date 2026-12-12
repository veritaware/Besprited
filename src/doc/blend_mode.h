// Document Library
// Aseprite  | Copyright (C) 2001-2015 David Capello
// Besprited | Copyright (C) 2026      Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#pragma once

#include <string>

namespace doc
{

enum class BlendMode
{
  // Special internal/undocumented alpha compositing and blend modes
  UNSPECIFIED = -1,
  SRC = -2,
  MERGE = -3,
  NEG_BW = -4, // Negative Black & White
  RED_TINT = -5,
  BLUE_TINT = -6,

  // Aseprite (.ase files) blend modes
  NORMAL = 0,
  MULTIPLY = 1,
  SCREEN = 2,
  OVERLAY = 3,
  DARKEN = 4,
  LIGHTEN = 5,
  COLOR_DODGE = 6,
  COLOR_BURN = 7,
  HARD_LIGHT = 8,
  SOFT_LIGHT = 9,
  DIFFERENCE = 10,
  EXCLUSION = 11,
  HSL_HUE = 12,
  HSL_SATURATION = 13,
  HSL_COLOR = 14,
  HSL_LUMINOSITY = 15,
  ADD = 16,
  SUBTRACT = 17
};

std::string blend_mode_to_string(BlendMode blendMode);

// Whether a value read from a file is a blend mode a layer can have.
inline bool is_layer_blend_mode(int value)
{
  return value >= int(BlendMode::NORMAL) && value <= int(BlendMode::SUBTRACT);
}

} // namespace doc
