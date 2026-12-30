// Document Library
// Copyright (C) 2026 Veritaware
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#pragma once

#include "doc/color.h"

#include <span>
#include <vector>

namespace doc
{
class Image;

namespace algorithm
{

// Enlarges the whole of 'src' into 'dst', which is exactly 'factor' times bigger.
using ScalerPass = void (*)(Image* dst, const Image* src, int factor);

// Returns the passes with the smallest total factor >= 'required', using the
// fewest passes. 'factors' must be greater than 1.
std::vector<int> plan_scale_factors(int required, std::span<const int> factors);

// Resizes 'src' into 'dst' with a scaler that only enlarges by whole factors,
// sampling the result with nearest-neighbor to reach the exact size. Pixels
// outside 'src' are transparent, or repeat the edge if maskColor is -1.
// The passes enlarge at least 'scale' times; 0 derives it from the image sizes.
void resize_with_scaler(const Image* src, Image* dst, color_t maskColor, std::span<const int> factors, ScalerPass pass,
                        int scale = 0);

} // namespace algorithm
} // namespace doc
