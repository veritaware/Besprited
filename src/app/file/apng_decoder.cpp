// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "app/file/apng_decoder.h"

#include "app/file/file.h"
#include "base/file_handle.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <zlib.h>

#include "png.h"

// Each frame is turned into a standalone PNG in memory and decoded by libpng,
// so only the chunk layout is handled here.
// https://www.w3.org/TR/png/#apng-frame-based-animation

namespace app
{

namespace
{

constexpr uint8_t kSignature[8] = {137, 80, 78, 71, 13, 10, 26, 10};

enum DisposeOp
{
  DisposeNone,
  DisposeBackground,
  DisposePrevious
};

enum BlendOp
{
  BlendSource,
  BlendOver
};

uint32_t read32(const uint8_t* p)
{
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

void append32(std::vector<uint8_t>& out, uint32_t value)
{
  for (int shift = 24; shift >= 0; shift -= 8)
    out.push_back(uint8_t(value >> shift));
}

void append_chunk(std::vector<uint8_t>& out, const char* type, std::span<const uint8_t> data)
{
  append32(out, uint32_t(data.size()));
  const size_t start = out.size();
  out.insert(out.end(), type, type + 4);
  out.insert(out.end(), data.begin(), data.end());
  append32(out, uint32_t(crc32(0, out.data() + start, uInt(out.size() - start))));
}

struct FrameControl
{
  uint32_t width = 0, height = 0, x = 0, y = 0;
  int duration = 100;
  int dispose = DisposeNone;
  int blend = BlendSource;
  std::vector<uint8_t> data; // zlib stream of the frame
};

struct Chunks
{
  std::span<const uint8_t> header, palette, transparency;
  bool animated = false;
  uint32_t declaredFrames = 0;
  int plays = 0;
  std::vector<FrameControl> frames;
  std::string animationError;
};

// Reads the chunks of the file. Problems with the animation are reported in
// Chunks::animationError, as the default image can still be usable.
bool read_chunks(std::span<const uint8_t> file, Chunks& chunks)
{
  if (file.size() < 8 || std::memcmp(file.data(), kSignature, 8) != 0)
    return false;

  bool seenData = false, seenEnd = false, firstFrameIsDefault = false;
  uint32_t sequence = 0;
  auto fail = [&chunks](const char* what)
  {
    if (chunks.animationError.empty())
      chunks.animationError = what;
  };

  for (size_t pos = 8; !seenEnd && file.size() - pos >= 12;)
  {
    const uint32_t length = read32(&file[pos]);
    if (length > file.size() - pos - 12)
      break;

    const std::string type((const char*)&file[pos + 4], 4);
    const auto data = file.subspan(pos + 8, length);
    const bool badCrc = uint32_t(crc32(0, &file[pos + 4], uInt(length + 4))) != read32(&file[pos + 8 + length]);
    pos += 12 + size_t(length);

    if (chunks.header.empty())
    {
      if (type != "IHDR" || length != 13)
        return false;
      chunks.header = data;
      if (badCrc)
        fail("corrupted image header");
      continue;
    }
    // These are rebuilt for every frame, so libpng can't check them there.
    if (badCrc && (type == "PLTE" || type == "tRNS" || type == "IDAT"))
      fail("corrupted image chunk");

    if (type == "IEND")
      seenEnd = true;
    else if (type == "PLTE")
      chunks.palette = data;
    else if (type == "tRNS")
      chunks.transparency = data;
    else if (type == "acTL" && !seenData)
    {
      chunks.animated = true;
      if (badCrc || length != 8)
        fail("invalid acTL chunk");
      else
      {
        chunks.declaredFrames = read32(&data[0]);
        chunks.plays = int(std::min<uint32_t>(read32(&data[4]), 0x7fffffff));
      }
    }
    else if (type == "IDAT")
    {
      seenData = true;
      if (firstFrameIsDefault)
        chunks.frames[0].data.insert(chunks.frames[0].data.end(), data.begin(), data.end());
    }
    else if (type == "fcTL" && chunks.animated)
    {
      if (badCrc || length != 26 || read32(&data[0]) != sequence++)
      {
        fail("invalid fcTL chunk");
        continue;
      }
      FrameControl frame;
      frame.width = read32(&data[4]);
      frame.height = read32(&data[8]);
      frame.x = read32(&data[12]);
      frame.y = read32(&data[16]);
      const int num = (data[20] << 8) | data[21];
      int den = (data[22] << 8) | data[23];
      if (den == 0)
        den = 100;
      frame.duration = int((int64_t(num) * 1000 + den / 2) / den);
      frame.dispose = data[24];
      frame.blend = data[25];

      const uint32_t width = read32(&chunks.header[0]);
      const uint32_t height = read32(&chunks.header[4]);
      if (!frame.width || !frame.height || frame.width > width || frame.height > height ||
          frame.x > width - frame.width || frame.y > height - frame.height)
        fail("frame outside the canvas");
      if (frame.dispose > DisposePrevious || frame.blend > BlendOver)
        fail("unknown dispose or blend operation");

      if (!seenData)
      {
        // The default image is the first frame of the animation.
        if (!chunks.frames.empty() || frame.x || frame.y || frame.width != width || frame.height != height)
          fail("invalid first frame");
      }

      firstFrameIsDefault = false;
      if (chunks.frames.size() < chunks.declaredFrames)
      {
        firstFrameIsDefault = !seenData;
        chunks.frames.push_back(std::move(frame));
      }
      else
        fail("too many frames");
    }
    else if (type == "fdAT" && chunks.animated)
    {
      if (badCrc || length < 4 || read32(&data[0]) != sequence++ || !seenData || firstFrameIsDefault ||
          chunks.frames.empty())
        fail("invalid fdAT chunk");
      else
        chunks.frames.back().data.insert(chunks.frames.back().data.end(), data.begin() + 4, data.end());
    }
  }

  if (chunks.animated)
  {
    if (!seenEnd)
      fail("truncated file");
    if (!chunks.declaredFrames || chunks.frames.size() != chunks.declaredFrames)
      fail("wrong number of frames");
    else if (std::ranges::any_of(chunks.frames, [](const FrameControl& f) { return f.data.empty(); }))
      fail("frame without data");
  }
  return !chunks.header.empty();
}

struct PngSource
{
  std::span<const uint8_t> data;
  size_t pos = 0;
};

void read_from_memory(png_structp png, png_bytep output, png_size_t length)
{
  auto source = (PngSource*)png_get_io_ptr(png);
  if (length > source->data.size() - source->pos)
    png_error(png, "unexpected end of file");
  std::memcpy(output, source->data.data() + source->pos, length);
  source->pos += length;
}

void quiet_error(png_structp png, png_const_charp)
{
  png_longjmp(png, 1);
}

void quiet_warning(png_structp, png_const_charp)
{
}

// Everything with a destructor lives in the caller, as libpng errors longjmp
// out of this function.
bool read_png(png_structp png, png_infop info, PngSource& source, bool keepIndices, size_t rowBytes, int height,
              std::vector<uint8_t>& pixels, std::vector<png_bytep>& rows)
{
  if (setjmp(png_jmpbuf(png)))
    return false;

  png_set_read_fn(png, &source, read_from_memory);
  png_set_user_limits(png, kMaxFileImageDimension, kMaxFileImageDimension);
  png_read_info(png, info);

  png_set_strip_16(png);
  png_set_packing(png);
  if (!keepIndices)
  {
    png_set_expand(png);
    png_set_add_alpha(png, 0xff, PNG_FILLER_AFTER);
  }
  png_set_interlace_handling(png);
  png_read_update_info(png, info);

  if (png_get_rowbytes(png, info) != rowBytes || int(png_get_image_height(png, info)) != height)
    return false;

  pixels.resize(rowBytes * height);
  rows.resize(height);
  for (int y = 0; y < height; ++y)
    rows[y] = pixels.data() + rowBytes * y;

  png_read_image(png, rows.data());
  return true;
}

bool decode_png(std::span<const uint8_t> data, bool keepIndices, int width, int height, int bytesPerPixel,
                std::vector<uint8_t>& pixels)
{
  png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, quiet_error, quiet_warning);
  if (!png)
    return false;

  png_infop info = png_create_info_struct(png);
  PngSource source{data};
  std::vector<png_bytep> rows;
  const bool ok = info && read_png(png, info, source, keepIndices, size_t(width) * bytesPerPixel, height, pixels, rows);

  png_destroy_read_struct(&png, &info, nullptr);
  return ok;
}

// APNG_BLEND_OP_OVER for one pixel; the alpha is the last byte.
void blend_over(uint8_t* dst, const uint8_t* src, int bytes)
{
  const int srcAlpha = src[bytes - 1];
  const int dstAlpha = dst[bytes - 1];
  if (srcAlpha == 0)
    return;
  if (srcAlpha == 255 || dstAlpha == 0)
    std::memcpy(dst, src, bytes);
  else
  {
    const int dstWeight = dstAlpha * (255 - srcAlpha);
    const int total = srcAlpha * 255 + dstWeight;
    for (int i = 0; i < bytes - 1; ++i)
      dst[i] = uint8_t((src[i] * srcAlpha * 255 + dst[i] * dstWeight + total / 2) / total);
    dst[bytes - 1] = uint8_t((total + 127) / 255);
  }
}

bool composite_animation(const Chunks& chunks, bool keepIndices, uint8_t clearIndex, bool oneFrame, ApngImage& image)
{
  const int bytes = image.bytesPerPixel();
  const size_t stride = size_t(image.width) * bytes;
  std::vector<uint8_t> canvas(stride * image.height, keepIndices ? clearIndex : 0);
  std::vector<uint8_t> previous, pixels, file, header(chunks.header.begin(), chunks.header.end());

  for (size_t i = 0; i < chunks.frames.size(); ++i)
  {
    const FrameControl& frame = chunks.frames[i];

    for (int b = 0; b < 4; ++b)
    {
      header[b] = uint8_t(frame.width >> (24 - 8 * b));
      header[4 + b] = uint8_t(frame.height >> (24 - 8 * b));
    }
    file.assign(kSignature, kSignature + 8);
    append_chunk(file, "IHDR", header);
    if (!chunks.palette.empty())
      append_chunk(file, "PLTE", chunks.palette);
    if (!chunks.transparency.empty())
      append_chunk(file, "tRNS", chunks.transparency);
    append_chunk(file, "IDAT", frame.data);
    append_chunk(file, "IEND", {});

    if (!decode_png(file, keepIndices, int(frame.width), int(frame.height), bytes, pixels))
      return false;

    // There is nothing to restore before the first frame.
    const int dispose = (i == 0 && frame.dispose == DisposePrevious ? DisposeBackground : frame.dispose);
    if (dispose == DisposePrevious)
      previous = canvas;

    const size_t frameStride = size_t(frame.width) * bytes;
    for (size_t y = 0; y < frame.height; ++y)
    {
      uint8_t* dst = canvas.data() + (frame.y + y) * stride + size_t(frame.x) * bytes;
      const uint8_t* src = pixels.data() + y * frameStride;

      if (frame.blend == BlendSource)
        std::memcpy(dst, src, frameStride);
      else if (keepIndices)
      {
        for (size_t x = 0; x < frame.width; ++x)
          if (src[x] >= image.palette.size() || image.palette[src[x]][3] != 0)
            dst[x] = src[x];
      }
      else
      {
        for (size_t x = 0; x < frame.width; ++x)
          blend_over(dst + x * bytes, src + x * bytes, bytes);
      }
    }

    image.frames.push_back({canvas, frame.duration});
    if (oneFrame)
      break;

    if (dispose == DisposeBackground)
    {
      for (size_t y = 0; y < frame.height; ++y)
        std::memset(canvas.data() + (frame.y + y) * stride + size_t(frame.x) * bytes, keepIndices ? clearIndex : 0,
                    frameStride);
    }
    else if (dispose == DisposePrevious)
      canvas = previous;
  }
  return true;
}

} // namespace

bool is_apng_file(const std::string& filename)
{
  base::FileHandle handle(base::open_file(filename, "rb"));
  FILE* fp = handle.get();
  uint8_t header[8];
  if (!fp || std::fread(header, 1, 8, fp) != 8 || std::memcmp(header, kSignature, 8) != 0)
    return false;

  // acTL must come before the first IDAT.
  while (std::fread(header, 1, 8, fp) == 8)
  {
    if (std::memcmp(header + 4, "acTL", 4) == 0)
      return true;

    const uint32_t length = read32(header);
    if (std::memcmp(header + 4, "IDAT", 4) == 0 || length > 0x7ffffff0 ||
        std::fseek(fp, long(length) + 4, SEEK_CUR) != 0)
      break;
  }
  return false;
}

bool decode_apng(std::span<const uint8_t> file, bool oneFrame, ApngImage& image, std::string& error)
{
  image = ApngImage();

  Chunks chunks;
  if (!read_chunks(file, chunks))
  {
    error = "Not a PNG file";
    return false;
  }

  const uint32_t width = read32(&chunks.header[0]);
  const uint32_t height = read32(&chunks.header[4]);
  const int colorType = chunks.header[9];
  if (!width || !height || width > uint32_t(kMaxFileImageDimension) || height > uint32_t(kMaxFileImageDimension))
  {
    error = "Invalid image dimensions";
    return false;
  }
  image.width = int(width);
  image.height = int(height);

  bool translucentEntries = false, nonOpaqueEntries = false;
  int clearIndex = -1;
  if (colorType == PNG_COLOR_TYPE_PALETTE)
  {
    const size_t ncolors = std::min<size_t>(chunks.palette.size() / 3, 256);
    for (size_t i = 0; i < ncolors; ++i)
    {
      const uint8_t alpha = (i < chunks.transparency.size() ? chunks.transparency[i] : 255);
      image.palette.push_back({chunks.palette[3 * i], chunks.palette[3 * i + 1], chunks.palette[3 * i + 2], alpha});
      nonOpaqueEntries |= (alpha < 255);
      translucentEntries |= (alpha > 0 && alpha < 255);
      if (alpha == 0 && clearIndex < 0)
        clearIndex = int(i);
    }
  }
  const bool sourceHasAlpha = (colorType & PNG_COLOR_MASK_ALPHA) != 0 ||
                              (colorType == PNG_COLOR_TYPE_PALETTE ? nonOpaqueEntries : !chunks.transparency.empty());

  auto setFormat = [&image, colorType](bool keepIndices)
  {
    if (keepIndices)
      image.format = ApngImage::Format::Indexed;
    else if (colorType == PNG_COLOR_TYPE_GRAY || colorType == PNG_COLOR_TYPE_GRAY_ALPHA)
      image.format = ApngImage::Format::Graya;
    else
      image.format = ApngImage::Format::Rgba;
  };

  const bool tooLarge =
      chunks.animationError.empty() && uint64_t(width) * height * chunks.frames.size() > kMaxApngPixels;

  if (chunks.animated && chunks.animationError.empty() && !tooLarge)
  {
    bool usesOver = false, needsTransparency = false;
    for (size_t i = 0; i < chunks.frames.size(); ++i)
    {
      const FrameControl& frame = chunks.frames[i];
      usesOver |= (frame.blend == BlendOver);
      needsTransparency |= (frame.dispose == DisposeBackground || (i == 0 && frame.dispose == DisposePrevious) ||
                            (i == 0 && (frame.width != width || frame.height != height)));
    }

    // Indices can be kept only if composing never creates a new color.
    const bool keepIndices = colorType == PNG_COLOR_TYPE_PALETTE && !(translucentEntries && usesOver) &&
                             (clearIndex >= 0 || !needsTransparency);
    setFormat(keepIndices);

    if (composite_animation(chunks, keepIndices, uint8_t(std::max(clearIndex, 0)), oneFrame, image))
    {
      image.animated = true;
      image.plays = chunks.plays;
      image.opaque = !sourceHasAlpha && !needsTransparency;
      return true;
    }
    chunks.animationError = "invalid frame data";
    image.frames.clear();
  }

  // Just the default image.
  const bool keepIndices = (colorType == PNG_COLOR_TYPE_PALETTE);
  setFormat(keepIndices);
  ApngFrame frame;
  if (!decode_png(file, keepIndices, image.width, image.height, image.bytesPerPixel(), frame.pixels))
  {
    error = "Invalid PNG image data";
    return false;
  }
  image.frames.push_back(std::move(frame));
  image.opaque = !sourceHasAlpha;
  if (chunks.animated)
  {
    const std::string problem = tooLarge ? "is too large to be loaded" : "is damaged (" + chunks.animationError + ")";
    image.warning = "The animation " + problem + ", only the default image was loaded.";
  }
  return true;
}

} // namespace app
