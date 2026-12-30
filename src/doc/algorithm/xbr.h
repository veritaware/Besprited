// Document Library
// Copyright (C) 2026 Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#pragma once

#include "doc/color.h"

namespace doc
{
class Image;
class Palette;

namespace algorithm
{

// Resizes 'src' into 'dst' with Hyllian's xBR-lv2. RGB and grayscale images are
// blended, while indexed images and bitmaps only get pixels of the source.
// Pixels outside 'src' are transparent, or repeat the edge if maskColor is -1.
// 'palette' is only used to compare colors of indexed images.
void resize_xbr(const Image* src, Image* dst, const Palette* palette, color_t maskColor);

} // namespace algorithm
} // namespace doc
