// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#pragma once

#include "app/file/format_options.h"

namespace app
{

// Data for animated PNG files. A document which has these options is saved
// as an animation even with the ".png" extension.
class ApngOptions : public FormatOptions
{
public:
  explicit ApngOptions(int plays = 0)
    : m_plays(plays)
  {
  }

  // Number of times the animation is played, 0 = forever.
  int plays() const { return m_plays; }

private:
  int m_plays;
};

} // namespace app
