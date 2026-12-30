// Document Library
// Aseprite  | Copyright (C) 2001-2015 David Capello
// Besprited | Copyright (C) 2026      Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#pragma once

namespace doc
{
class Image;

namespace algorithm
{

void rotsprite_image(Image* dst, const Image* src, const Image* mask, double x1, double y1, double x2, double y2,
                     double x3, double y3, double x4, double y4);

} // namespace algorithm
} // namespace doc
