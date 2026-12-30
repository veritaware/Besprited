// Document Library
// Aseprite  | Copyright (C) 2001-2016 David Capello
// Besprited | Copyright (C) 2026      Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#pragma once

#include "doc/color.h"

namespace doc
{
class Image;

namespace algorithm
{

// Enlarges the top-left src_w x src_h region of 'src' into 'dst' (same pixel
// format, at least twice/thrice that size). Colors must match exactly and the
// region's edge pixels are repeated outside of it.
void scale2x_image(Image* dst, const Image* src, int src_w, int src_h);
void scale3x_image(Image* dst, const Image* src, int src_w, int src_h);

// Resizes 'src' into 'dst' with as many Scale2x/3x passes as needed. See
// resize_with_scaler() about 'maskColor' and 'scale'.
void resize_scale2x(const Image* src, Image* dst, color_t maskColor, int scale = 0);

} // namespace algorithm
} // namespace doc
