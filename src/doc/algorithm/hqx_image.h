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
class RgbMap;

namespace algorithm
{

// Resizes 'src' into 'dst' with as many HQ2x/3x/4x passes as needed. See
// resize_with_scaler() for 'maskColor' and 'scale'. 'palette' and 'rgbmap' are
// only used by indexed images.
void resize_hqx(const Image* src, Image* dst, const Palette* palette, const RgbMap* rgbmap, color_t maskColor,
                int scale = 0);

} // namespace algorithm
} // namespace doc
