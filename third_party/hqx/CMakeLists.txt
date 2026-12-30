# Copyright (C) 2026 Veritaware

# LGPL-2.1-or-later, see COPYING. Kept apart from the MIT-licensed doc-lib.
add_library(hqx STATIC
  hq2x.c
  hq3x.c
  hq4x.c)

target_include_directories(hqx PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
