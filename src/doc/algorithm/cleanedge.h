// Document Library
// Copyright (C) 2026 Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#pragma once

namespace doc
{
class Image;
class Palette;

namespace algorithm
{

// Draws 'src' into the parallelogram given by its corners (same layout as
// parallelogram()) using the CleanEdge algorithm. 'palette' is only used
// to compare colors of indexed images.
void cleanedge_image(Image* dst, const Image* src, const Image* mask, int x1, int y1, int x2, int y2, int x3, int y3,
                     int x4, int y4, const Palette* palette = nullptr);

} // namespace algorithm
} // namespace doc
