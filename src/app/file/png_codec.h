// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#pragma once

#include "gfx/rect.h"

#include <cstdint>
#include <vector>

#include "png.h"

namespace doc
{
class Image;
}

namespace app
{

// Converts "width" pixels of the image, starting at (x, y), into a row of
// 8-bit PNG samples of the given color type.
void convert_png_row(const doc::Image* image, int x, int y, int width, int colorType, uint8_t* dst);

// Encodes a region of the image as a standalone PNG file in memory. The
// palette and alpha values are used only by PNG_COLOR_TYPE_PALETTE.
bool encode_png(const doc::Image* image, const gfx::Rect& rect, int colorType, const std::vector<png_color>& palette,
                const std::vector<png_byte>& trans, std::vector<uint8_t>& output);

} // namespace app
