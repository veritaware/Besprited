// Document Library
// Aseprite  | Copyright (C) 2001-2015 David Capello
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

// A box that isn't rotated nor smaller than 'src' (it may be flipped) is
// enlarged with Scale2x/3x alone, treating pixels outside 'src' as 'outside'
// (transparent, or repeating the edge if -1).
void rotsprite_image(Image* dst, const Image* src, const Image* mask, double x1, double y1, double x2, double y2,
                     double x3, double y3, double x4, double y4, color_t outside = color_t(-1));

} // namespace algorithm
} // namespace doc
