// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "app/file/png_codec.h"

#include "doc/doc.h"

namespace app
{

using namespace doc;

void convert_png_row(const Image* image, int x, int y, int width, int colorType, uint8_t* dst)
{
  switch (colorType)
  {
  case PNG_COLOR_TYPE_RGB_ALPHA:
  case PNG_COLOR_TYPE_RGB:
  {
    auto src = (const uint32_t*)image->getPixelAddress(x, y);
    for (int i = 0; i < width; ++i)
    {
      const uint32_t c = *(src++);
      *(dst++) = rgba_getr(c);
      *(dst++) = rgba_getg(c);
      *(dst++) = rgba_getb(c);
      if (colorType == PNG_COLOR_TYPE_RGB_ALPHA)
        *(dst++) = rgba_geta(c);
    }
    break;
  }
  case PNG_COLOR_TYPE_GRAY_ALPHA:
  case PNG_COLOR_TYPE_GRAY:
  {
    auto src = (const uint16_t*)image->getPixelAddress(x, y);
    for (int i = 0; i < width; ++i)
    {
      const uint16_t c = *(src++);
      *(dst++) = graya_getv(c);
      if (colorType == PNG_COLOR_TYPE_GRAY_ALPHA)
        *(dst++) = graya_geta(c);
    }
    break;
  }
  case PNG_COLOR_TYPE_PALETTE:
  {
    auto src = (const uint8_t*)image->getPixelAddress(x, y);
    for (int i = 0; i < width; ++i)
      *(dst++) = *(src++);
    break;
  }
  }
}

static void write_to_vector(png_structp png, png_bytep data, png_size_t length)
{
  auto output = (std::vector<uint8_t>*)png_get_io_ptr(png);
  output->insert(output->end(), data, data + length);
}

static void flush_vector(png_structp)
{
}

// Everything with a destructor lives in the caller, as libpng errors longjmp
// out of this function.
static bool write_png(png_structp png, png_infop info, const Image* image, const gfx::Rect& rect, int colorType,
                      const std::vector<png_color>& palette, const std::vector<png_byte>& trans,
                      std::vector<uint8_t>& row, std::vector<uint8_t>& output)
{
  if (setjmp(png_jmpbuf(png)))
    return false;

  png_set_write_fn(png, &output, write_to_vector, flush_vector);
  png_set_IHDR(png, info, rect.w, rect.h, 8, colorType, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE,
               PNG_FILTER_TYPE_BASE);
  if (colorType == PNG_COLOR_TYPE_PALETTE)
  {
    png_set_PLTE(png, info, palette.data(), (int)palette.size());
    if (!trans.empty())
      png_set_tRNS(png, info, trans.data(), (int)trans.size(), nullptr);
  }
  png_write_info(png, info);

  for (int y = 0; y < rect.h; ++y)
  {
    convert_png_row(image, rect.x, rect.y + y, rect.w, colorType, row.data());
    png_write_row(png, row.data());
  }

  png_write_end(png, info);
  return true;
}

bool encode_png(const Image* image, const gfx::Rect& rect, int colorType, const std::vector<png_color>& palette,
                const std::vector<png_byte>& trans, std::vector<uint8_t>& output)
{
  output.clear();
  std::vector<uint8_t> row(rect.w * 4);

  png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
  if (!png)
    return false;

  png_infop info = png_create_info_struct(png);
  const bool ok = info && write_png(png, info, image, rect, colorType, palette, trans, row, output);

  png_destroy_write_struct(&png, &info);
  return ok;
}

} // namespace app
