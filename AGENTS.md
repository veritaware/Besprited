# AGENTS.md

This file provides guidance to AI agents (e.g. Claude Code – claude.ai/code) when working with code in this repository.

## Project overview

Besprited is a free/open-source 2D sprite editor and animation tool, written in C++23. It is a fork of
[LibreSprite](https://github.com/LibreSprite/LibreSprite) (itself a GPLv2 fork of the last open-source
Aseprite), maintained largely as a single-developer opinionated fork. Scripting is powered by an embedded
QuickJS-ng engine (vendored as a git submodule).

## Build commands

The source must be cloned recursively (submodules under `third_party/`):

```
git clone --recursive https://github.com/Veritaware/Besprited
git submodule update --init --recursive   # if already cloned
```

Standard out-of-tree CMake + Ninja build:

```
mkdir build && cd build
cmake -G Ninja -DENABLE_TESTS=on ..
ninja besprited
```

- `besprited` is the main target (also aliased as `libresprite` for backward compatibility). The
  executable it produces is named `Besprited` on Windows and macOS, `besprited` elsewhere.
- Build type defaults to `RelWithDebInfo`; other types: `Debug`, `Release`, `Profile` (a custom profiling
  build type set up in the root `CMakeLists.txt`).
- Key CMake options (see root `CMakeLists.txt`): `ENABLE_TESTS`, `WITH_WEBP_SUPPORT`,
  `WITH_GTK_FILE_DIALOG_SUPPORT`, `WITH_DESKTOP_INTEGRATION`,
  `USE_SDL3_BACKEND` (on by default), `USE_SDL2_BACKEND` (deprecated fallback, off by default; selecting it
  turns SDL3 off; to be removed after the 1.27.03 release),
  `ENABLE_MEMLEAK`, `FULLSCREEN_PLATFORM`.
- Install with `ninja install` from the `build` directory.
- Full platform dependency lists (Linux/Windows/macOS/Android) are in `INSTALL.md`.

### Static analysis

From the `build` directory:

```
cmake --build . --target cppcheck    # requires cppcheck
cmake --build . --target clang-tidy  # requires clang-tidy
```

### Tests

Unit tests live in the top-level `test/` directory (mirroring the `src/` module layout) and must be
enabled via `-DENABLE_TESTS=on` at configure time. They use GoogleTest, provided by `test/CMakeLists.txt`
via `FetchContent` — a system-installed GTest is used when available, otherwise a pinned copy is fetched
at configure time (no submodule). Test discovery is automatic: any `*_tests.cpp` file inside a module's
`test/<module>/` directory (`base`, `gfx`, `doc`, `render`, `css`, `ui`, `app/file`, `app`) becomes its
own standalone test executable and CTest entry — see the `find_tests(...)` calls in `test/CMakeLists.txt`.

```
ninja                 # builds all *_tests executables too
ctest                 # run the full suite from the build dir
ctest -R <test_name>  # run a single test executable (name == the *_tests.cpp basename)
./bin/some_tests       # or run the built test binary directly
```

A few modules (`src/clip`, `src/undo`, and the vendored `third_party/observable`) keep their own
self-contained `tests/CMakeLists.txt` (with a local `add_<module>_test()` helper and a tiny in-tree
test header) rather than the GoogleTest suite under `test/`.

### Shell commands started by the agent

Any shell command an agent starts that could plausibly hang or run for a long time — builds and test runs
(`ninja`, `ctest`, test binaries), launching the app, polling/wait loops, watchers, network calls — **must
have a timeout killswitch** so it can never be left running indefinitely:

- Wrap it in `timeout <duration> <cmd>` (e.g. `timeout 300 ctest -j8`, `timeout 8 ./bin/besprited`), and/or
  set the Bash tool's own `timeout` parameter.
- Wait/poll loops must be bounded (a fixed iteration count or deadline), never `while true` / `until` with no
  exit. Prefer waiting on the background task's completion notification over hand-rolled polling.
- Don't start background commands (`run_in_background`) or watchers without a bounded lifetime, and don't
  leave them running once their result has been read; stop them.
- When launching the GUI for a smoke test, always give it a short `timeout` so the window can't outlive the
  check.

## Architecture

The codebase is organized under `src/` as a strict dependency-layered set of modules — each module only
depends on modules below it. This is documented in detail per-module in `src/<module>/README.md`; read
those before making non-trivial changes to a module you're unfamiliar with. Summary (see `src/README.md`
for the canonical version):

- **Level 0 (no internal deps):** `base` (utf8, sha1, fs, threading, memory primitives), `clip`
  (clipboard), `css` (a pseudo-stylesheet library used for skinning), `fixmath` (fixed-point math), `flic`
  (FLI/FLC loader), `gfx` (point/size/rect/region/color primitives), `script` (the QuickJS-based scripting
  engine), `undo` (generic undoable-command history), `wacom` (Wintab tablet definitions).
- **Level 1:** `cfg` (INI-style settings load/save, depends on `base`), `gen` (depends on `base`; a
  build-time code generator, see below).
- **Level 2:** `doc` (the document/sprite data model; depends on `base`, `fixmath`, `gfx`), `she`
  (platform abstraction layer over SDL3, with a deprecated SDL2 fallback; depends on `base`, `gfx`, `wacom`).
- **Level 3:** `filters` (image effects), `render` (renders documents to bitmaps), `ui` (the portable
  widget toolkit — buttons, windows, text fields — built on `she`).
- **Level 4:** `app` — the actual application: commands (`app/commands/cmd_*.cpp`, one file per editor
  command/menu action), editors, UI screens (`app/ui/`), file format codecs, etc. This is where most
  feature work happens.
- **Level 5:** `main` — process entry point wiring `app` together.

### Code generation (`gen`)

`src/gen` is a build-time tool that turns XML into generated C++ so things are checked at compile time
rather than parsed at runtime. It generates from three families of XML input:

1. Widget subclasses from `data/widgets/*.xml` (so widget trees defined in XML get typed C++ accessors).
2. Config wrappers from a `config-metadata.xml`-style file, replacing manual
   `get/set_config_int/bool/string()` calls.
3. Theme-data accessor classes from `data/skins/default/` (colors, styles, slices, etc.).

If you're adding a new widget/dialog defined in `data/widgets/` or a new theme slice, expect a
corresponding generated accessor rather than hand-writing lookup code.

### Scripting

Scripting API is documented in `SCRIPTING.md`. The engine stack is:

- `third_party/quickjs` — the QuickJS-ng submodule (Besprited deliberately keeps this instead of
  LibreSprite's single-file `quickjs-amalgam`; delta links the `qjs` + `qjs-libc` targets).
- `third_party/delta` — LibreSprite's vendored "delta" layer (`Interpreter`, `Extension`, `JSON::Value`,
  `di.hpp`) that wraps QuickJS behind an engine-agnostic C++ API. `QuickJSInterpreter.cpp` carries a small
  Besprited shim (`JS_NewStringLenBin`) for an API only the amalgam provides.
- `src/script/` — just `value.h` (`script::Value` is an alias of `JSON::Value`) and the console
  `EngineDelegate` interface.
- `src/app/script/` — `AppScripting` (engine lifetime, event queue, tick pump) and `api/*_script.cpp`, one
  delta `Extension` per exposed object (Sprite, Layer, Storage, ...), registered via
  `di::provide<Extension, ...>` and picked up with `di::injectAll<Extension>()`.

User-facing scripts live under `data/scripts/`. Script-engine tests live in `test/script/` (delta level)
and `test/app/script_api_tests.cpp` (app API level).

## Contribution conventions

- Branches: `trunk` is the primary development branch (this repo's default). Feature/PR branches for
  Besprited should be named `username/short-description`.
  \
  LibreSprite integration (merging upstream changes, preparing fixes for LibreSprite) is done in the separate
  `veritaware/LibreSprite-integration` repository, not here; there is no more `ls-develop` branch that used
  to exist on this repo.
- Keep source code comments brief and to the point – **don't be overly verbose** when explaining the decisions
  made in the code and do not document trivial/obvious parts of the code.
- Commit messages: imperative mood ("Fix bug", not "Fixed bug"), subject line ≤ 50 chars, reference closed
  issues (e.g. "Fixes #123"). For non-source changes (docs, workflows, issue templates, etc.), add a
  trailing `NO_SW_CHANGE` line to skip GitHub build workflows.
- AI-assisted contributions are allowed but must be reviewed/understood by the human submitting them, and
  must be marked as **AI-assisted** (not Co-Authored) in the commit
  (e.g. `Assisted-by: Claude Sonnet 5.5 <noreply@anthropic.com>`, **do not use** `Co-Authored-by:`).
  See `AI_USAGE.md` for the full policy — unreviewed/low-quality AI output is grounds for immediate PR
  rejection.
- **Formatting before committing:** run `git clang-format trunk` (clang-format 23.x, see
  `CONTRIBUTING.md`) on your changes and commit the result. It only touches the lines you changed; never
  reformat whole files. The `Clang Format Check` CI workflow fails the PR otherwise.
- **Code review before committing:** after generating or modifying code, an agent must run a code review of
  the changes (e.g. the `/code-review` skill, or a review subagent) **before** committing, and fix or
  explicitly report the findings. For the review use the most adequate model available on your setup or
  within your pricing plan that could handle tangled debugging and changes that cut across modules.
  This does not replace the human review required above.
- **Copyright headers:** for every `.h`/`.hpp`/`.c`/`.cpp`/`.xml`/`CMakeLists.txt` file you modify, check
  the copyright header in the first ~10 lines and update/add the Besprited/Veritaware line to cover the
  current year, e.g. `// Besprited | Copyright (C) 2026 Veritaware` (check `src/app/app.cpp`, `data/gui.xml`,
  `src/CMakeLists.txt` for formatting examples). For a brand-new file with no prior author to align against,
  drop the `Besprited | ` prefix and use a bare `// Copyright (C) 2026 Veritaware` instead — the prefix
  exists only to line up multiple authors/years on separate lines. For exempt files list check
  `.github/copyright-exempt.txt`.
