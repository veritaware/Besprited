// Document Library
// Aseprite  | Copyright (C) 2001-2016 David Capello
// Besprited | Copyright (C) 2026      Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#pragma once

#include "doc/color.h"
#include "gfx/fwd.h"

namespace doc
{
class Image;
class Palette;
class RgbMap;

namespace algorithm
{

enum ResizeMethod
{
  RESIZE_METHOD_NEAREST_NEIGHBOR,
  RESIZE_METHOD_BILINEAR,
  RESIZE_METHOD_ROTSPRITE,
  RESIZE_METHOD_HQX,
  RESIZE_METHOD_XBR,
};

// Resizes the source image 'src' to the destination image 'dst'.
//
// Warning: If you are using the RESIZE_METHOD_BILINEAR, it is
// recommended to use 'fixup_image_transparent_colors' function
// over the source image 'src' BEFORE using this routine.
//
// 'scale' is used by RESIZE_METHOD_HQX, and by RESIZE_METHOD_ROTSPRITE when it
// only enlarges: the whole factor to enlarge by
// (0 derives it from the image sizes). Pass the same one for every cel, as
// rounded cel sizes may otherwise pick different passes.
void resize_image(const Image* src, Image* dst, ResizeMethod method, const Palette* palette, const RgbMap* rgbmap,
                  color_t maskColor, int scale = 0);

// It does not modify the image to the human eye, but internally
// tries to fixup all colors that are completelly transparent
// (alpha = 0) with the average of its 4-neighbors.  Useful if you
// want to use resize_image() with images that contains
// transparent pixels.
void fixup_image_transparent_colors(Image* image);

} // namespace algorithm
} // namespace doc
