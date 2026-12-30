# hqx

HQ2x, HQ3x and HQ4x magnification filters by Maxim Stepin, in the C
implementation by Cameron Zemek and others.

- Source: <https://github.com/grom358/hqx>, commit
  `a1c7d415f4bb7b947c4c2e47faf220b0148f4bac`
- License: LGPL-2.1-or-later, see `COPYING`

Built as its own static library, so that the license stays apart from the
MIT-licensed `src/doc`.

## Local changes

`hq2x.c`, `hq3x.c` and `hq4x.c` are unmodified. `init.c` and `hqx.c` (the
command-line tool) are not included.

- `common.h`
  - RGB to YUV is computed with integer math instead of read from a 64 MB
    table.
  - Alpha takes part in the difference test: fully transparent pixels are equal
    to each other and differ from any visible pixel.
  - Blending weights colors by their alpha.
- `hqx.h`: `hqxInit()` and the DLL import/export macros are removed.

Pixels are `0xAARRGGBB`; `doc::algorithm::resize_hqx()` converts from and to
Besprited's layout.
