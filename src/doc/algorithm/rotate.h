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

void scale_image(Image* dst, const Image* src, int dst_x, int dst_y, int dst_w, int dst_h, int src_x, int src_y,
                 int src_w, int src_h);

void rotate_image(Image* dst, const Image* src, int x, int y, int w, int h, int cx, int cy, double angle);

void parallelogram(Image* dst, const Image* src, const Image* mask, double x1, double y1, double x2, double y2,
                   double x3, double y3, double x4, double y4);

} // namespace algorithm
} // namespace doc
