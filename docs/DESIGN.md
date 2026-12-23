# Design Decisions

This file records architectural decisions for the XBoing modernization using
the lightweight [Nygard ADR format](https://cognitect.com/blog/2011/11/15/documenting-architecture-decisions).

## ADR-001: Use CMake as the sole build system

**Status:** Accepted

**Context:**
MODERNIZATION.md listed "Meson (or CMake)" as the target build system. Both are
capable of managing the SDL2 migration. However, the project already has a mature
CMake setup: a 154-line root `CMakeLists.txt`, a 134-line `tests/CMakeLists.txt`,
`CMakePresets.json` for Debug and ASan configurations, and a CI workflow that
exercises both presets. No Meson infrastructure exists.

Introducing Meson would mean maintaining two build systems in parallel during the
transition, doubling the surface area for CI and contributor onboarding. The
project has a single maintainer and a single platform target (Linux); the
polyglot flexibility of Meson offers no practical advantage here.

**Decision:**
CMake is the build system for the entire modernization. We will not introduce
Meson. SDL2 dependency discovery, backend switching, and all future build
infrastructure will be implemented in CMake.

**Consequences:**

- Contributors only need to learn one build system.
- Existing CI, presets, and test infrastructure carry forward unchanged.
- If a future need arises that CMake cannot satisfy, this decision can be
  revisited — but the burden of proof is on the alternative.

## ADR-002: XDG Base Directory path resolution

**Status:** Accepted

**Context:**
The game resolves file paths via compile-time `#define`s (`HIGH_SCORE_FILE`,
`LEVEL_INSTALL_DIR`, `SOUNDS_DIR`) with optional `getenv()` overrides
(`XBOING_SCORE_FILE`, `XBOING_LEVELS_DIR`, `XBOING_SOUND_DIR`). This pattern is
duplicated across 12+ callsites in 7 files. Save and score files go to `$HOME`
as dotfiles (`.xboing-scores`, `.xboing.scr`).

MODERNIZATION.md calls for XDG Base Directory compliance at runtime. The XDG
spec defines standard locations for user data (`$XDG_DATA_HOME`, defaulting to
`$HOME/.local/share`) and system data (`$XDG_DATA_DIRS`, defaulting to
`/usr/local/share:/usr/share`).

**Decision:**
Introduce a `paths` module (`src/paths.c`, `include/paths.h`) that centralizes
all file path resolution. The module is pure C with no X11 or SDL2 dependency.

Resolution priority for read-only assets (levels, sounds):

1. Legacy env var (`XBOING_LEVELS_DIR` / `XBOING_SOUND_DIR`) — backward compat
2. `XDG_DATA_DIRS` search — each dir + `/xboing/levels/<file>`, first match
3. `XDG_DATA_HOME` — `$HOME/.local/share/xboing/levels/<file>`
4. CWD fallback — `./levels/<file>` (development mode)

Resolution priority for writable state (scores, saves):

1. Legacy env var (`XBOING_SCORE_FILE` — global scores only)
2. Existing legacy file on disk — `$HOME/.xboing-scores` etc. (migration compat)
3. XDG default — `$XDG_DATA_HOME/xboing/scores.dat` etc. (fresh installs)

Design constraints:

- Caller-provided buffers (no malloc, no static buffers).
- `paths_init_explicit()` accepts injected env values for deterministic testing.
- The module is introduced and tested in isolation. Wiring into legacy callsites
  is a separate follow-up to keep commits focused and reviewable.

**Consequences:**

- All path logic lives in one place instead of 12+ scattered callsites.
- Legacy env vars continue to work — no user-visible behavior change.
- XDG-compliant locations are available for packaged installs.
- `paths_init_explicit()` makes the module fully testable without `setenv()`.
- Wiring requires touching 7 legacy files; deferring that to a separate PR
  limits blast radius and keeps this change reviewable.

## ADR-003: FHS-compliant CMake install targets

**Status:** Accepted

**Context:**
The CMake build had zero `install()` rules. The binary and assets only worked when
run from the repository root because all path defines were relative (`./levels`,
`./sounds`). This made it impossible for downstream packagers to install the game
to standard system locations.

The legacy code already has a two-tier path resolution mechanism: environment
variable first (`XBOING_LEVELS_DIR`, etc.), then compile-time define
(`LEVEL_INSTALL_DIR`, etc.). This means we can switch between development and
installed paths purely through compile definitions — no C source changes needed.

**Decision:**
Add a CMake option `XBOING_USE_INSTALLED_PATHS` (default `OFF`) that controls
whether compile definitions use relative paths (development) or absolute FHS paths
(installed). Add `install()` rules for the binary, levels, sounds, docs, and man
page regardless of the option setting.

Two modes:

- **Default** (`OFF`): relative paths (`./levels`, `./sounds`). The existing
  development workflow is unchanged — `./xboing` runs from the repo root.
- **Packager** (`ON`): absolute paths via `GNUInstallDirs`
  (`${CMAKE_INSTALL_FULL_DATADIR}/xboing/levels`, etc.). The installed binary
  finds assets at their FHS locations.

FHS install layout:

```text
${CMAKE_INSTALL_BINDIR}/xboing
${CMAKE_INSTALL_DATADIR}/xboing/levels/*.data
${CMAKE_INSTALL_DATADIR}/xboing/sounds/*.au
${CMAKE_INSTALL_DATADIR}/xboing/docs/problems.doc
${CMAKE_INSTALL_MANDIR}/man6/xboing.6
```

A CMake preset (`install`) provides the packager configuration with
`CMAKE_INSTALL_PREFIX=/usr` and `XBOING_USE_INSTALLED_PATHS=ON`.

What is explicitly out of scope:

- `paths.c` XDG integration (ADR-002, separate wiring task)
- `.desktop` file, AppStream metadata, icons
- CPack packaging configuration
- `HIGH_SCORE_FILE` relocation (deferred to `paths.c` wiring)

**Consequences:**

- Packagers can build and install with `cmake --preset install && cmake --install`.
- Development workflow is completely unchanged (default OFF).
- No C source files are modified — the existing compile-define mechanism is reused.
- `FILES_MATCHING PATTERN` in install rules excludes stale `CVS/` directories.
- The `install` preset disables tests (`BUILD_TESTING=OFF`) since installed
  builds do not need the test harness.

## ADR-004: SDL2 window and renderer architecture

**Status:** Accepted

**Context:**
The original XBoing creates 10 X11 sub-windows via `CreateAllWindows()` in
`stage.c` (main, play, score, level, message, special, time, input, block,
type). The main window is 575x720 pixels (`PLAY_WIDTH + MAIN_WIDTH + 10` by
`PLAY_HEIGHT + MAIN_HEIGHT + 10`, per `stage.c:240-242`). All rendering goes
through Xlib calls (`XCopyArea`, `XFillRectangle`) targeting these sub-windows.

SDL2 uses a fundamentally different model: one window, one GPU-accelerated
renderer, with all drawing expressed as texture copies and draw primitives.
There is no concept of sub-windows. The multi-window Xlib layout must be
replaced with logical regions drawn into a single render target.

MODERNIZATION.md calls for SDL2 rendering with integer scaling and
fullscreen support. The game targets pixel-art aesthetics (XPM bitmaps),
so nearest-neighbor scaling is essential.

**Decision:**
Create an `sdl2_renderer` module (`src/sdl2_renderer.c`, `include/sdl2_renderer.h`)
that manages a single SDL2 window and renderer. Key design points:

1. **Fixed logical resolution (575x720).** The game always renders at the
   original XBoing resolution. `SDL_RenderSetLogicalSize()` handles
   letterboxing and scaling to the physical window.

2. **2x default scale, resizable window.** The physical window opens at
   1150x1440 (2x logical) with `SDL_WINDOW_RESIZABLE`. Users can resize
   freely; SDL2 letterboxes automatically.

3. **Fullscreen-desktop mode.** `SDL_WINDOW_FULLSCREEN_DESKTOP` (no mode
   switch) for instant toggle. The logical size is preserved.

4. **Opaque context struct.** `sdl2_renderer_t` is heap-allocated and
   opaque. No global state. All functions take a context pointer. This
   makes the module testable and supports future multi-window scenarios
   (e.g., detached level editor).

5. **Static library boundary.** Built as `libsdl2_renderer.a`, conditional
   on `SDL2_FOUND`. The legacy `xboing` target is completely untouched —
   SDL2 stays optional. Test targets link against the static library.

6. **Nearest-neighbor scaling.** `SDL_HINT_RENDER_SCALE_QUALITY` set to
   `"nearest"` to preserve pixel-art sharpness at all scale factors.

7. **Software renderer fallback.** If `SDL_RENDERER_ACCELERATED` fails
   (e.g., CI dummy driver), falls back to `SDL_RENDERER_SOFTWARE`.

What this module does NOT do (deferred to later beads):

- Logical region definitions (xboing-oaa.6 — layout module)
- Texture loading (xboing-oaa.2 — asset pipeline)
- Font rendering (xboing-oaa.3 — SDL2_ttf integration)
- Color system (xboing-oaa.4 — colormap replacement)
- Event loop (the module creates the window, not the event pump)

**Consequences:**

- All SDL2 window/renderer setup lives in one module with a clean API.
- The 575x720 logical resolution preserves exact layout compatibility with
  the original X11 sub-window geometry.
- Tests run under `SDL_VIDEODRIVER=dummy` — no display required in CI.
- The opaque context pattern avoids the global state that made the original
  X11 code hard to test.
- Future layout work can define logical regions that map 1:1 to the original
  sub-window positions, rendering into the single SDL2 target.

## ADR-005: SDL2 texture loading and caching

**Status:** Accepted

**Context:**
XBoing loads 188 XPM sprites at compile time via `#include "bitmaps/balls/ball1.xpm"`,
creates X11 Pixmap+Mask pairs with `XpmCreatePixmapFromData()`, and draws them with
`RenderShape()` (XSetClipMask + XCopyArea). All 180 PNG equivalents already exist
at `assets/images/` (8-bit RGBA with alpha transparency, same dimensions as originals).

The SDL2 renderer (ADR-004) provides the `SDL_Renderer*` needed to create
`SDL_Texture` objects. This module handles the loading and caching of those
textures. Rendering them to screen is a separate concern (future bead).

**Decision:**
Create an `sdl2_texture` module (`src/sdl2_texture.c`, `include/sdl2_texture.h`)
that loads PNG images into SDL_Texture objects and caches them for O(1) lookup
by string key. Key design points:

1. **String keys** (e.g., `"balls/ball1"`). Derived from the file path relative
   to the base directory with the `.png` extension stripped. No enum with 180
   entries to maintain. A future sprite catalog module can map game concepts to
   keys.

2. **Eager loading.** All PNGs are loaded at init, matching the legacy pattern
   where all XPM bitmaps are compiled in and created at startup. 180 small files
   (~100KB total) make this trivial.

3. **FNV-1a hash map with open addressing.** 256 slots for ~180 entries gives
   ~70% load factor. The table is write-once at init (plus optional `load_file()`
   calls) and read-many per frame. Linear probing is cache-friendly and simple.

4. **Recursive `opendir()`/`readdir()` for directory walking.** Avoids `nftw()`
   which uses static state in its callback and complicates parameter passing.
   Recursive `opendir()` keeps the scan state on the call stack.

5. **`sdl2_texture_load_file()` public seam.** Enables testing individual
   texture loads without scanning a directory tree. Also supports late-loading
   of assets that are not in the base directory.

6. **Opaque context struct.** Same pattern as `sdl2_renderer_t`: heap-allocated,
   no global state, fully testable.

7. **Borrowed renderer pointer.** The cache stores the `SDL_Renderer*` but does
   not own it. The caller must ensure the renderer outlives the texture cache
   (natural in practice: renderer is created first, destroyed last).

8. **Partial load tolerance.** Individual file failures are logged but do not
   abort cache creation. Only structural failures (NULL renderer, IMG_Init
   failure, unreadable base directory) cause `create()` to return NULL.

What this module does NOT do (deferred to later beads):

- Sprite rendering (separate concern: draw commands, source rects, dest rects)
- Animation frame management (game modules own frame sequencing)
- Sprite sheet/atlas packing (premature optimization for 180 small textures)
- Color tinting/palette manipulation (xboing-oaa.4)
- `paths.c` integration (base_dir string is the seam for future wiring)

**Consequences:**

- All PNG loading and caching lives in one module with a clean API.
- Game modules will look up textures by key (`"balls/ball1"`) rather than
  indexing into global Pixmap arrays.
- Tests use the dummy video driver and real PNGs, verifying actual SDL2
  texture creation end-to-end.
- The `load_file()` seam enables targeted tests without full directory scans.
- The 256-slot hash map is adequate for the current 180 textures with room for
  growth. If the asset count doubles, the constant can be increased.

## ADR-006: SDL2 TTF font rendering

**Status:** Accepted

**Context:**
XBoing loads four Adobe Helvetica XLFD bitmap fonts at startup via
`XLoadQueryFont()` in `init.c:225-253`:

| Global | XLFD pattern | Size | Style |
| -------- | ------------- | ------ | ------- |
| `titleFont` | `-adobe-helvetica-bold-r-*-*-24-*` | 24pt | Bold |
| `textFont` | `-adobe-helvetica-medium-r-*-*-18-*` | 18pt | Regular |
| `dataFont` | `-adobe-helvetica-bold-r-*-*-14-*` | 14pt | Bold |
| `copyFont` | `-adobe-helvetica-medium-r-*-*-12-*` | 12pt | Regular |

Three text drawing functions in `misc.c:122-185` handle all 161 text rendering
call sites across 18 files: `DrawText`, `DrawShadowText`, and
`DrawShadowCentredText`. XLFD bitmap fonts (`xfonts-75dpi`, `xfonts-100dpi`)
are disappearing from modern Linux distributions — they are no longer installed
by default.

Liberation Sans (metrically equivalent Helvetica substitute, SIL Open Font
License) is already bundled at `assets/fonts/` with Regular and Bold variants.
SDL2_TTF is already discovered by `pkg_check_modules` in CMakeLists.txt.

**Decision:**
Create an `sdl2_font` module (`src/sdl2_font.c`, `include/sdl2_font.h`) that
loads Liberation Sans TTF fonts via SDL2_TTF and provides text drawing functions
matching the legacy API surface. Key design points:

1. **Enum-indexed font slots.** Four fonts are stored in a fixed-size array
   indexed by `sdl2_font_id_t` (TITLE, TEXT, DATA, COPY). A hash map or
   dynamic container would be over-engineering for exactly four entries.

2. **Transient texture per draw.** Each text draw call follows the pattern:
   `TTF_RenderUTF8_Blended()` → `SDL_CreateTextureFromSurface()` →
   `SDL_RenderCopy()` → destroy texture. This matches the legacy immediate-mode
   rendering where `XDrawString()` draws directly without caching. At ~20 text
   draws per frame, the overhead is negligible. Text caching can be added later
   if profiling shows it matters.

3. **Fixed 2px shadow offset.** `SDL2F_SHADOW_OFFSET = 2` matches the legacy
   `DrawShadowText` which draws at `(x+2, y+2)` with black, then `(x, y)` with
   the foreground color.

4. **`y` = top of text area.** Both legacy `DrawText` (which adds
   `font->ascent` internally before calling `XDrawString`) and
   `SDL_RenderCopy` use top-left origin. The caller provides the top of the
   text area in both systems, preserving coordinate semantics.

5. **`SDL_Color` for color parameters.** The legacy code uses `int` X11 pixel
   values. The SDL2 path uses `SDL_Color` (RGBA). Bridging legacy color names
   to `SDL_Color` values is the responsibility of the color system module
   (xboing-oaa.4), not this module.

6. **No `numChar` parameter.** The legacy `DrawText` accepts a `numChar`
   parameter, but nearly all 161 call sites pass `-1` (full string). Callers
   that need a substring can truncate before calling. This simplifies the API.

7. **All-or-nothing font loading.** If any of the four TTF fonts fails to open,
   `sdl2_font_create()` returns NULL. All four fonts are required for the game
   to render correctly. This is stricter than the legacy code (which falls back
   to `fixed` font), but appropriate for a controlled asset set where missing
   fonts indicate a packaging or installation error.

8. **Opaque context struct.** Same pattern as `sdl2_renderer_t` and
   `sdl2_texture_t`: heap-allocated, no global state, fully testable.

What this module does NOT do (deferred to later beads):

- Wiring into legacy 161 call sites (separate migration task)
- Color name resolution (`"red"` → `SDL_Color`) (xboing-oaa.4)
- Text caching (premature; profile first if needed)
- Rich text, word wrapping, or multi-line rendering (game uses single-line text)
- Changes to the legacy `xboing` target

**Consequences:**

- All TTF font management lives in one module with a clean API.
- The four-slot enum provides compile-time safety — no string lookups for fonts.
- Tests run under `SDL_VIDEODRIVER=dummy` with real TTF files, verifying actual
  SDL2_TTF rendering end-to-end.
- Liberation Sans metrics closely match the original Helvetica, minimizing
  layout adjustments when wiring into legacy call sites.
- The transient texture approach is simple and correct; caching is a future
  optimization if profiling justifies it.

## ADR-007: SDL2 RGBA color system

**Status:** Accepted

**Context:**
The legacy XBoing uses X11 PseudoColor/TrueColor colormaps to manage colors.
Eight named color globals (`red`, `tann`, `yellow`, `green`, `white`, `black`,
`blue`, `purple`) are initialized via `ColourNameToPixel()` in `init.c:180-191`,
which calls `XParseColor()` + `XAllocColor()` to convert X11 color names to
pixel values. Two gradient arrays (`reds[7]`, `greens[7]`) initialized from hex
shorthand (`#f00` through `#300`, `#0f0` through `#030`) in
`init.c:193-217` drive the border glow animation in `sfx.c`.

SDL2 uses direct RGBA color values (`SDL_Color` structs) rather than colormap
indices. The X11 color indirection (name → pixel index → actual RGB) is
unnecessary in SDL2's TrueColor-only world.

**Decision:**
Create an `sdl2_color` module (`src/sdl2_color.c`, `include/sdl2_color.h`) that
provides precomputed RGBA color data matching the legacy X11 color values.
Key design points:

1. **No opaque context.** Unlike the renderer, texture, and font modules,
   the color system has no mutable state and owns no SDL resources. All data
   is `static const` in the `.c` file, accessed through pure functions.

2. **Enum-indexed named colors.** `sdl2_color_id_t` enumerates the 8 legacy
   globals (RED, TAN, YELLOW, GREEN, WHITE, BLACK, BLUE, PURPLE). Lookup by
   enum is O(1) array indexing with bounds checking.

3. **X11 rgb.txt values.** All RGBA values are verified against
   `/usr/share/X11/rgb.txt` to ensure exact color matching. Notably, X11
   "green" is RGB(0, 255, 0), not CSS "green" RGB(0, 128, 0).

4. **Precomputed gradient arrays.** `sdl2_color_red_gradient(i)` and
   `sdl2_color_green_gradient(i)` return 7-step gradients matching the legacy
   hex values. The X11 3-digit hex `#RGB` expansion rule (each digit repeated:
   `#d00` → `#DD0000`) is applied at compile time, not runtime.

5. **String lookup function.** `sdl2_color_by_name()` supports both named
   colors ("red", "yellow") and 3-digit hex shorthand ("#f00", "#0b0"),
   case-insensitive. This is the migration seam for `ColourNameToPixel()`
   call sites that use string color names.

6. **Static library.** Built as `libsdl2_color.a`, conditional on `SDL2_FOUND`.
   No SDL2_image or SDL2_ttf dependency — only the base SDL2 header for
   `SDL_Color`.

What this module does NOT do:

- Full X11 color name database (only the 8 names the game uses)
- 6-digit hex parsing `#RRGGBB` (not used by legacy code)
- Runtime colormap allocation or palette manipulation
- Wiring into legacy call sites (separate migration task)

**Consequences:**

- Color values are compile-time constants with zero runtime overhead.
- The enum + function API provides type safety over the legacy `int` pixel
  values — callers cannot accidentally pass a random integer as a color.
- Tests verify exact RGBA values against X11 rgb.txt, gradient monotonicity,
  and cross-consistency between named colors and gradient arrays.
- The `by_name()` function provides a drop-in replacement path for legacy
  `ColourNameToPixel()` calls during migration.

## ADR-008: SDL2 cursor management

**Status:** Accepted

**Context:**
The legacy XBoing uses 5 cursor types managed via `ChangePointer()` in
`init.c:702-745`. Four use `XCreateFontCursor()` with X11 cursor font
shapes (`XC_watch`, `XC_plus`, `XC_hand2`, `XC_pirate`). The invisible
cursor uses `XCreatePixmapCursor()` with a blank 1x1 pixmap. The function
frees the previous cursor with `XFreeCursor()` before creating a new one
(create-on-switch pattern). Call sites: 1 in `main.c` (initial hide),
8 in `editor.c` (mode-dependent cursor changes).

**Decision:**
Create an `sdl2_cursor` module (`src/sdl2_cursor.c`, `include/sdl2_cursor.h`)
that pre-creates all cursor types and switches between them. Key design points:

1. **Opaque context with pre-created cursors (best-effort).** Unlike the
   legacy create-on-switch pattern, cursor handles are created upfront in
   `sdl2_cursor_create()` and cached for the context lifetime. Switching
   is O(1) `SDL_SetCursor()` with no allocation. Creation is best-effort:
   some video drivers (e.g. dummy for CI) don't support system cursors.
   Missing cursors are stored as NULL and `set()` gracefully skips
   `SDL_SetCursor` while still tracking the active cursor ID.

2. **System cursors.** SDL2 system cursors (`SDL_CreateSystemCursor`) map
   directly to platform-native cursors:
   - `SDL2CUR_WAIT` → `SDL_SYSTEM_CURSOR_WAIT`
   - `SDL2CUR_PLUS` → `SDL_SYSTEM_CURSOR_CROSSHAIR`
   - `SDL2CUR_POINT` → `SDL_SYSTEM_CURSOR_HAND`
   - `SDL2CUR_SKULL` → `SDL_SYSTEM_CURSOR_CROSSHAIR` (no pirate equivalent)
   - `SDL2CUR_NONE` → hidden via `SDL_ShowCursor(SDL_DISABLE)`

3. **Skull cursor substitute.** SDL2 has no pirate/skull system cursor.
   Crosshair is used as a stand-in because the skull cursor only appears
   in the level editor during block deletion — crosshair is the closest
   contextual match. A custom cursor image could replace this later.

4. **Visibility toggle for NONE.** Rather than creating a transparent
   cursor (which is platform-dependent), `SDL2CUR_NONE` hides the cursor
   via `SDL_ShowCursor(SDL_DISABLE)` and re-shows it when switching to any
   visible cursor type.

5. **Current cursor tracking.** The context tracks which cursor ID is
   active, queryable via `sdl2_cursor_current()`. This enables editor code
   to check the current state without maintaining a separate variable.

What this module does NOT do:

- Custom cursor images (could be added for skull via `SDL_CreateColorCursor`)
- Pointer grabbing (SDL2 handles this differently; separate concern)
- Wiring into legacy call sites (separate migration task)

**Consequences:**

- Cursor creation is all-or-nothing at context init, matching the pattern
  of other SDL2 modules.
- No per-switch allocation or deallocation eliminates the create/free churn
  of the legacy pattern.
- Tests verify all cursor types can be created and set in headless mode
  (`SDL_VIDEODRIVER=dummy`).

## ADR-009: SDL2 logical render regions

**Status:** Accepted

**Context:**
The legacy XBoing creates 10 X11 child windows inside `mainWindow` via
`CreateAllWindows()` in `stage.c:218-371`. Each child window acts as an
independent rendering surface with its own coordinate system: `playWindow`
(495x580 at offset 35,60), `scoreWindow` (224x42 at 35,10),
`levelWindow` (286x52 at 284,5), `messWindow` (247x30 at 35,655),
`specialWindow` (180x35 at 292,655), `timeWindow` (61x35 at 477,655),
plus editor-only `blockWindow` and `typeWindow`, and a centered modal
`inputWindow`. A `bufferWindow` provides double-buffering.

SDL2 uses a single renderer with `SDL_RenderSetClipRect()` for region-scoped
drawing, eliminating the need for child windows entirely.

**Decision:**
Create an `sdl2_regions` module (`src/sdl2_regions.c`,
`include/sdl2_regions.h`) that defines named `SDL_Rect` constants for all
game regions. Key design points:

1. **No opaque context.** Like the color module, regions are pure static
   data — `SDL_Rect` constants with no mutable state. All coordinates are
   computed from the legacy stage.c formulas and verified by tests.

2. **Nine named regions.** `sdl2_region_id_t` enumerates all legacy
   sub-windows: PLAY, SCORE, LEVEL, MESSAGE, SPECIAL, TIMER (gameplay),
   EDITOR, EDITOR_TYPE (editor mode), and DIALOGUE (modal input).
   The `bufferWindow` is omitted — SDL2's renderer handles double-buffering
   internally.

3. **Logical coordinates.** All regions use the 575x720 logical coordinate
   system matching `SDL2R_LOGICAL_WIDTH` x `SDL2R_LOGICAL_HEIGHT` from the
   renderer module. `SDL_RenderSetLogicalSize()` handles scaling to physical
   window size.

4. **Hit testing.** `sdl2_region_hit_test(x, y)` maps a logical pixel
   coordinate to its containing region, useful for mouse click dispatch.

5. **Static library.** Built as `libsdl2_regions.a`, conditional on
   `SDL2_FOUND`. Only depends on base SDL2 for `SDL_Rect` and
   `SDL_PointInRect`.

What this module does NOT do:

- `SDL_RenderSetClipRect` calls (callers apply clip rects as needed)
- Region resizing or dynamic layout (fixed logical coordinates)
- Wiring into legacy call sites (separate migration task)

**Consequences:**

- Region coordinates are verified against the legacy stage.c formulas by
  20 characterization tests, ensuring pixel-accurate layout matching.
- The enum + function API provides type safety and centralized coordinate
  management — no magic numbers scattered across rendering code.
- Hit testing enables clean mouse event routing without manual coordinate
  comparisons at each call site.

## ADR-010: SDL2_mixer audio system

**Status:** Accepted
**Date:** 2026-02-25
**Bead:** xboing-0lu.1

**Context:**

The legacy audio system uses a fork+pipe architecture that writes raw audio
data to `/dev/dsp` (OSS). This requires a long-lived child process, platform-
specific driver files (12 drivers for different Unix variants), and only
supports sequential playback of Sun Audio (.au) files. OSS is deprecated on
modern Linux; `/dev/dsp` no longer exists without compatibility layers.

**Decision:**

Replace the fork+pipe architecture with SDL2_mixer:

- **Opaque context pattern** — `sdl2_audio_t` allocated by `create()`, freed
  by `destroy()`. No globals, fully testable.
- **Eager WAV caching** — `create()` scans the sound directory, loads all
  `.wav` files via `Mix_LoadWAV()`, and stores them in an FNV-1a hash map
  keyed by basename (e.g., "boing.wav" -> key "boing"). Same hash map
  pattern as `sdl2_texture.c`.
- **WAV format** — SDL2_mixer natively loads WAV. All 46 sounds already
  have `.wav` versions alongside the legacy `.au` files.
- **Concurrent playback** — `Mix_PlayChannel(-1, chunk, 0)` auto-picks the
  first available channel. 16 channels allocated by default (legacy could
  only play one sound at a time).
- **Global volume** — `set_volume()` applies to all channels via
  `Mix_Volume(-1, vol)`. The legacy `playSoundFile()` accepted a per-call
  volume parameter but every driver implementation ignored it.
- **Best-effort loading** — individual WAV load failures are logged but do
  not abort initialization. Only structural failures (Mix_OpenAudio failure,
  unreadable directory) cause `create()` to return NULL.
- **SDL_AUDIODRIVER=dummy** — headless CI testing works without a real audio
  device. Mix_OpenAudio, Mix_LoadWAV, and Mix_PlayChannel all succeed
  (silently) under the dummy audio driver.

**What we are NOT doing:**

- Wiring into legacy 161 call sites (separate migration task)
- Per-call volume control (legacy always ignored it; bead xboing-0lu.2)
- Streaming audio or music playback (game only uses short sound effects)
- Converting .au files (WAV versions already exist)

**Consequences:**

- The ~220-line module replaces 12 platform-specific audio drivers and the
  fork+pipe child process architecture.
- Sound effects are cached in memory for O(1) lookup and instant playback
  with no file I/O per play call.
- Concurrent playback enables overlapping sound effects (e.g., ball bounce
  and block break simultaneously), improving the audio experience.
- 24 characterization tests verify caching, playback, volume control, and
  error handling under the dummy audio driver.

## ADR-011: SDL2 input action mapping

**Status:** Accepted
**Date:** 2026-02-25
**Bead:** xboing-cks.3

**Context:**

The legacy input system uses `XLookupString()` to convert X11 KeyPress events
into `KeySym` values, then routes them through nested switch/if chains in
`main.c` (`handleGameKeys`, `handleIntroKeys`, `handleMiscKeys`,
`handleSpeedKeys`, etc.). Key bindings are hardcoded as `XK_*` constants.
Mouse input is polled separately via `XQueryPointer()`. There is no way to
rebind keys without recompiling.

**Decision:**

Replace the XKeySym switch dispatch with a scancode-to-action mapping layer:

- **Action enum** — 31 game actions covering movement, gameplay, menu
  navigation, global controls, and 9 speed levels. Editor-specific actions
  are deferred to the editor migration bead.
- **Dual binding slots** — each action supports up to 2 scancodes
  (primary + secondary), matching legacy dual bindings (e.g., Left arrow
  OR J for paddle left).
- **Reverse lookup table** — a `SDL_Scancode -> action` array
  (`SDL_NUM_SCANCODES` entries) provides O(1) event dispatch. Rebuilt
  automatically when bindings change.
- **Level + edge trigger** — `pressed()` returns true while a key is held;
  `just_pressed()` returns true only for the first frame (filtered by
  `event->key.repeat`). Matches legacy behavior where movement uses
  held state and one-shot actions use key-down events.
- **Mouse tracking** — position and button state updated from
  `SDL_MOUSEMOTION` / `SDL_MOUSEBUTTONDOWN` / `SDL_MOUSEBUTTONUP` events.
- **Modifier queries** — `shift_held()` for the few legacy actions that
  distinguish case (e.g., h vs H for global vs personal scores).
- **Rebindable at runtime** — `bind()` / `reset_bindings()` API with
  validation. No config file serialization yet (deferred to config bead).

**Default bindings match legacy XBoing controls:**

| Action | Primary | Secondary |
| ------ | ------- | --------- |
| Left | Left arrow | J |
| Right | Right arrow | L |
| Shoot | K | - |
| Pause | P | - |
| Quit | Q | - |
| Speed 1-9 | 1-9 | - |

**Known limitation — scancode vs keysym:**

Legacy used `XK_plus` (Shift+=) for volume up and `XK_equal` for the debug
next-level command. Since both share `SDL_SCANCODE_EQUALS`, scancode-only
mapping cannot distinguish them. Volume up keeps the `=` key (more commonly
used); next-level was moved to backslash (`\`). If modifier-aware bindings
are needed in the future, the binding model can be extended to include a
required modifier mask.

**What we are NOT doing:**

- Wiring into legacy event loop (separate migration task)
- Editor-specific key bindings (editor migration bead)
- Config file serialization of bindings (config bead xboing-1fr.3)
- Gamepad/joystick support (not in original game)
- Modifier-aware bindings (scancode+Shift combos — deferred, see above)

**Consequences:**

- Game logic queries semantic actions instead of raw keycodes, decoupling
  input handling from platform-specific key representations.
- The rebinding API enables future key configuration without recompilation.
- Dual-binding key-up correctly tracks per-scancode state — releasing one
  bound key does not clear the action while the other is still held.
- 40 characterization tests verify default bindings, key press/release state
  tracking, dual-binding behavior, edge triggers, mouse input, modifier
  queries, rebinding, and error handling.

## ADR-012: Game state machine with function pointer dispatch

**Status:** Accepted
**Date:** 2026-02-25
**Bead:** xboing-cks.2

**Context:**

The legacy game loop dispatches to mode handlers via a `switch(mode)` in
`main.c:handleGameStates()` (16 cases). Mode transitions are scattered across
key handlers and subsystem callbacks, with `Reset*()` initialization functions
called manually before each transition. There are no exit hooks — cleanup is
implicit. The `oldMode` global exists only for dialogue save/restore.

**Decision:**

Replace the switch dispatch with a function pointer table:

- **Opaque context pattern** — `sdl2_state_t` allocated by `create()`, freed
  by `destroy()`. No globals, fully testable.
- **Mode enum** — 16 values matching legacy `MODE_*` defines (include/main.h).
  `SDL2ST_BALL_WAIT` and `SDL2ST_WAIT` preserved for compatibility even though
  the legacy code never assigns them.
- **Handler registration** — `register()` takes a `sdl2_state_mode_def_t`
  struct with three optional callbacks: `on_enter`, `on_update`, `on_exit`.
  This replaces the scattered `Reset*()` pattern with centralized hooks.
- **Centralized transition** — `transition()` calls `on_exit` for the old mode,
  then `on_enter` for the new mode. Same-mode transitions are no-ops.
- **Dialogue push/pop** — `push_dialogue()` saves the current mode and enters
  `SDL2ST_DIALOGUE`; `pop_dialogue()` restores it. Replaces the legacy
  `oldMode` save/restore in dialogue.c.
- **Frame counter** — incremented by `update()` except in `SDL2ST_PAUSE` and
  `SDL2ST_DIALOGUE`, matching legacy behavior (main.c:1283).
- **Gameplay query** — `is_gameplay()` returns true for `GAME`, `PAUSE`,
  `BALL_WAIT`, `WAIT` — matching legacy key dispatch routing to
  `handleGameKeys()` vs `handleIntroKeys()`.
- **Pure C** — no SDL2 dependency. The state machine is game logic, not
  platform code.

**What we are NOT doing:**

- Wiring into legacy event loop (separate migration task)
- Implementing the actual mode handlers (each mode's update/enter/exit logic
  stays in its original module until migrated)
- Changing mode numbering or semantics

**Consequences:**

- The ~300-line module replaces the 16-case switch dispatch with O(1) function
  pointer lookup.
- Enter/exit hooks eliminate the error-prone pattern of manually calling
  `Reset*()` before every mode transition.
- Dialogue push/pop is type-safe with clear error states, replacing the
  fragile global `oldMode` variable.
- 37 tests across 10 groups verify transitions, callback ordering, dialogue
  save/restore, frame counter behavior, and all query functions.

## ADR-013: Fixed-timestep game loop with accumulator

**Status:** Accepted
**Date:** 2026-02-25
**Bead:** xboing-cks.1

**Context:**

The legacy game loop in `main.c` uses `XPending()`/`XPeekEvent()` for input and
`sleepSync()` with `usleep(speed * 300)` for frame pacing. The effective tick
interval is `1500 * (10 - speedLevel)` microseconds, giving 9 speed levels from
warp 1 (13.5ms, ~74 tps) to warp 9 (1.5ms, ~667 tps). This couples physics
rate to sleep precision and CPU scheduling jitter.

**Decision:**

Replace the sleep-based timing with a fixed-timestep accumulator pattern:

- **Opaque context pattern** — `sdl2_loop_t` allocated by `create()`, freed
  by `destroy()`. No globals, fully testable via synthetic time injection.
- **Time-source agnostic** — callers pass `elapsed_ms` from `SDL_GetTicks64()`
  delta or inject synthetic time for testing. No internal clock dependency.
- **Microsecond precision** — accumulator tracks time in microseconds to handle
  sub-millisecond tick intervals at high speed levels (warp 9 = 1.5ms).
- **Tick/render separation** — `tick_fn` fires zero or more times per update
  (once per consumed interval); `render_fn` fires exactly once with an
  interpolation alpha in [0.0, 1.0).
- **9 speed levels** — `tick_interval_us = 1500 * (10 - speed_level)`, matching
  the legacy formula exactly. Speed can be changed mid-game; the accumulator
  is preserved across speed changes.
- **Spiral-of-death prevention** — `SDL2L_MAX_TICKS_PER_UPDATE` (10) caps the
  number of logic ticks per frame. When hit, the accumulator is cleared to
  prevent perpetual catch-up after breakpoints or suspends.
- **Pause semantics** — when paused, `update()` returns 0 and does not dispatch
  callbacks. On unpause, the accumulator is cleared to prevent a burst of
  catch-up ticks from time elapsed while paused.
- **NULL-safe callbacks** — either `tick_fn` or `render_fn` may be NULL.
- **Pure C** — no SDL2 dependency. The loop timing is game logic, not
  platform code.

**What we are NOT doing:**

- Wiring into SDL2 event loop (separate migration task — the main loop will
  call `sdl2_loop_update()` with the delta from `SDL_GetTicks64()`)
- Implementing `SDL_WaitEvent` for pause mode (handled by the event loop layer)
- Variable timestep or frame-rate-independent physics (fixed timestep is
  simpler and matches legacy behavior)
- Render interpolation in game modules (alpha is provided but interpolation
  is a future enhancement)

**Consequences:**

- The ~210-line module replaces `sleepSync()` / `usleep()` with deterministic
  accumulator-based timing.
- All 9 legacy speed levels are reproduced exactly with sub-millisecond
  precision.
- 35 tests across 11 groups verify tick dispatch, accumulator behavior, speed
  changes, pause semantics, spiral-of-death clamping, and alpha interpolation.
- Synthetic time injection enables fully deterministic testing with no sleep
  or wall-clock dependency.

## ADR-014: Command-line option parsing

**Status:** Accepted
**Date:** 2026-02-25
**Bead:** xboing-1fr.4

**Context:**

The legacy CLI parser in `init.c:507-693` uses `compareArgument()` — a
case-sensitive prefix matcher implemented with `strncmp()` — to parse 17
command-line options. Four of
these are X11-specific (`-display`, `-sync`, `-usedefcmap`, `-noicon`) and
have no SDL2 equivalent. The parser is tightly coupled to global variables
(`noSound`, `grabPointer`, `debug`, etc.) and calls side-effecting functions
(`SetUserSpeed()`, `SetNickName()`, `PrintUsage()`) during parsing.

**Decision:**

Extract CLI parsing into a standalone pure-C module with no SDL2 dependency:

- **Config struct pattern** — `sdl2_cli_config_t` is a plain struct returned
  by `sdl2_cli_config_defaults()`, populated by `sdl2_cli_parse()`. Caller
  wires values into SDL2 subsystems; parser has no side effects.
- **Exact match** — drops the legacy prefix-matching behavior to avoid
  ambiguity. Options must be typed in full (e.g., `-speed`, not `-sp`).
- **13 options preserved** — all gameplay-affecting options from legacy:
  `-help`, `-usage`, `-version`, `-setup`, `-scores`, `-debug`, `-keys`,
  `-sound`, `-nosfx`, `-grab`, `-speed N`, `-startlevel N`, `-maxvol N`,
  `-nickname STR`.
- **4 options dropped** — `-display` (SDL2 uses `SDL_VIDEODRIVER`),
  `-sync` (no X protocol sync), `-usedefcmap` (no colormap),
  `-noicon` (SDL2 handles window icons via API).
- **Status code return** — `SDL2C_EXIT_*` codes signal informational flags
  (help, version, setup, scores) — caller decides how to print and exit.
  `SDL2C_ERR_*` codes signal parse errors with `bad_option` out-parameter.
- **Nickname truncation** — matches legacy behavior of silently truncating
  nicknames longer than 20 characters.
- **Integer validation** — `strtol()` with `ERANGE` and `INT_MIN`/`INT_MAX`
  bounds checking replaces legacy `atoi()` (which silently returns 0 on
  non-numeric input).  Non-numeric arguments return `ERR_INVALID_VALUE`
  (distinct from `ERR_MISSING_VALUE` for exhausted argv).

**What we are NOT doing:**

- Printing help text, version info, or scores (caller responsibility)
- Wiring parsed values into SDL2 subsystems (integration task)
- Supporting environment variable overrides for CLI options
- Implementing `--long-option` syntax (preserving legacy single-dash style)

**Consequences:**

- The ~240-line module replaces the 186-line coupled parser with a pure
  function that is fully testable without any display, audio, or game state.
- 44 tests across 11 groups verify defaults, NULL safety, all exit flags,
  all boolean flags, integer range validation, nickname handling, error
  paths, option combinations, and status strings.
- No SDL2 dependency — the library links with only libc.

## ADR-015: Callback-based ball physics system

**Status:** Accepted
**Date:** 2026-02-25
**Bead:** xboing-1ka.1

**Context:**

`ball.c` is 2093 lines with tight X11 coupling: `Display`/`Window` parameters
on every function, 48 XPM pixmap loads, `XRectInRegion()` for block collision,
and 10+ extern globals (`frame`, `speedLevel`, `paddlePos`, `paddleDx`, etc.).
This makes it impossible to test, impossible to port incrementally, and the
single largest obstacle to SDL2 migration.

Six pure physics functions are already extracted to `ball_math.c` (207 lines,
16 characterization tests). `ball_types.h` has the `BALL` struct and constants
with no X11 dependency. The extraction proved the approach works.

**Decision:**

Create a `ball_system` module (`src/ball_system.c`, `include/ball_system.h`)
that owns the `BALL` array and all physics logic, communicating side effects
through an injected callback table. Key design points:

1. **Opaque context pattern.** `ball_system_t` is heap-allocated and opaque.
   No global state. All functions take a context pointer. Same pattern as
   `sdl2_state_t`, `sdl2_loop_t`, and other modernized modules.

2. **Environment struct replaces extern globals.** `ball_system_env_t`
   carries the 10 values that `ball.c` reads from globals (`frame`,
   `speedLevel`, `paddlePos`, `paddleDx`, `GetPaddleSize()`, etc.).
   Passed per-frame to `ball_system_update()`, never cached. This makes
   the module deterministic and testable without global state setup.

3. **Callback table for side effects.** `ball_system_callbacks_t` has 7
   function pointers replacing direct calls to other modules:
   - `check_region` — replaces `XRectInRegion()` for block collision
   - `on_block_hit` — replaces `HandleTheBlocks()` side-effect dispatch
   - `cell_available` — replaces direct block grid queries in teleport
   - `on_sound` — replaces `playSoundFile()` calls
   - `on_score` — replaces `AddToScore()` calls
   - `on_message` — replaces `SetCurrentMessage()` calls
   - `on_event` — replaces lifecycle side effects (DeadBall, AddABullet)

   Any callback may be NULL (no-op). This enables testing with stubs and
   allows the integration layer to wire in either legacy X11 or SDL2
   implementations.

4. **No rendering.** The module reports render state via
   `ball_system_get_render_info()`. The integration layer draws using
   SDL2 textures or legacy X11 pixmaps. Rendering is never the ball
   system's concern.

5. **Block collision abstracted.** The `check_region` callback replaces
   `XRectInRegion()`, allowing the ball system to work with legacy X11
   regions during transition OR a future pure-C collision system.

6. **Reuses ball_math.c.** Calls existing extracted functions for paddle
   bounce, speed normalization, ball-to-ball collision, and grid conversion.
   No duplication.

7. **Preserves known bugs.** The line 1744 bug (via `ball_math_collide()`)
   and zero-velocity clamp (via `ball_math_normalize_speed()`) are preserved
   as characterized by the existing 16 ball_math tests.

8. **Three-PR decomposition.** The module is too large for a single PR:
   - PR 1: Header + lifecycle + ball management + queries (~550 lines)
   - PR 2: State machine + wall/paddle collision (~550 lines added)
   - PR 3: Block collision + ball-to-ball + multiball (~400 lines added)

**What we are NOT doing:**

- Block system port (xboing-1ka.2 — separate bead)
- SDL2 rendering of balls (integration layer, future task)
- EyeDude collision (separate module concern)
- Asset conversion XPM to PNG (separate infrastructure)
- Wiring into the game loop (integration layer)
- Modifying ball_math.c or ball_types.h (reused as-is)

**Consequences:**

- The ball physics module becomes fully testable with CMocka stubs, no
  display or window system required.
- The callback table provides a clean seam between ball physics and the
  rest of the game — either legacy X11 or SDL2 can implement the callbacks.
- The environment struct eliminates 10+ extern globals, making data flow
  explicit and deterministic.
- The three-PR approach keeps each change reviewable while building toward
  the complete port.
- The guide direction table, state machine dispatch, and all physics math
  are preserved exactly as characterized by existing tests.

## ADR-016: Pure C block grid system with diagonal cross-product collision

**Status:** Accepted

**Context:**

The legacy `blocks.c` (2,614 lines) owns the 18x9 block grid and uses X11
Region objects (`XPolygonRegion`, `XRectInRegion`) for collision detection.
Each block has 4 triangular regions (top, bottom, left, right) created by
`CalculateBlockGeometry()`.  These X11 Region pointers are stored in
`struct aBlock` and must be explicitly destroyed with `XDestroyRegion()`.
This is the tightest X11 coupling in the block system.

The `ball_system` module (ADR-015) already abstracts collision via a
`check_region` callback.  We need a pure C implementation of this callback
that produces equivalent results without any X11 dependency.

**Decision:**

Create a `block_system` module (`src/block_system.c`, `include/block_system.h`)
that owns the block grid and replaces X11 Region objects with on-the-fly
diagonal cross-product math:

1. **No stored regions.** Each block stores only its bounding box
   (`x, y, width, height`).  The 4 triangular regions are fully defined by
   these values and computed during collision checks.

2. **Diagonal cross-product algorithm.** The block rectangle is divided into
   4 triangles by its two diagonals.  Two cross-product values (`d1`, `d2`)
   determine which triangle the ball center falls in:

   ```text
   d1 = w * (by - y) - h * (bx - x)     (TL-BR diagonal)
   d2 = h * (x + w - bx) - w * (by - y) (TR-BL diagonal)

   d1 <= 0, d2 >= 0  =>  TOP
   d1 >= 0, d2 <= 0  =>  BOTTOM
   d1 >= 0, d2 >= 0  =>  LEFT
   d1 <= 0, d2 <= 0  =>  RIGHT
   ```

3. **Three-step collision check:**
   - AABB overlap test (ball bounding box vs block bounding box)
   - Diagonal cross-product to determine hit face
   - Adjacency filter (suppress hit if neighbor in that direction is occupied)

4. **Callback-compatible API.** `block_system_check_region()` and
   `block_system_cell_available()` match the callback signatures in
   `ball_system.h`, allowing direct use as callbacks.

5. **Opaque context pattern** matching `ball_system_t` — heap-allocated,
   no globals, fully testable.

**Consequences:**

- Eliminates all X11 Region dependency from block collision detection.
- The center-point approach (vs. legacy rect-region intersection) may produce
  slightly different results at extreme corners, but the ball system already
  simplifies compound regions to single values, so gameplay impact is minimal.
- The adjacency filter preserves the key legacy behavior of suppressing
  bounces at block junctions.
- Block info catalog, geometry calculation, and grid queries are all pure C
  with zero platform dependencies.

## ADR-017: Pure C paddle system

**Status:** Accepted

**Context:**

The legacy `paddle.c` (346 lines) manages paddle position, size, and
control flags.  Every function takes `Display *display, Window window`
parameters for X11 rendering (pixmap clear/draw).  The actual logic is
simple: keyboard velocity steps, mouse position mapping, wall clamping,
reverse controls, and three-step size transitions.

The `ball_system_env_t` already reads paddle state (`paddle_pos`,
`paddle_dx`, `paddle_size`) from the environment struct.  We need a
pure C module to own and compute these values.

**Decision:**

Create a `paddle_system` module (`src/paddle_system.c`,
`include/paddle_system.h`) with opaque context pattern:

1. **Position update** via `paddle_system_update(ctx, direction, mouse_x)`.
   Keyboard mode adds/subtracts `PADDLE_VELOCITY` (10).  Mouse mode uses
   the legacy formula: `pos = mouse_x - (main_width / 2) + half_width`.

2. **Reverse controls** swap keyboard direction and mirror mouse X
   (`play_width - mouse_x`), matching legacy `MovePaddle()` exactly.

3. **Size transitions** via `change_size(ctx, shrink)`: HUGE to MEDIUM to
   SMALL (or reverse), clamped at extremes.

4. **Delta tracking:** mouse mode computes `dx = mouse_x - previous_mouse_x`
   per frame.  Keyboard mode returns dx=0, matching legacy behavior where
   `paddleDx` is only set for mouse control.

5. **Render info snapshot** provides position, Y coordinate
   (`play_height - DIST_BASE`), pixel width, and size type for the
   integration layer to draw.

**Consequences:**

- Eliminates all X11 dependency from paddle logic.
- The mouse position formula preserves the per-size offset from legacy
  `MovePaddle()` (cursor-to-center offset varies by paddle width).
- The module does not own sticky bat behavior (ball catching) — that
  remains in `ball_system`.  The sticky flag is stored here as a
  convenience for the render layer.

### ADR-018: Pure C gun/bullet system

**Status:** Accepted
**Date:** 2026-02-25
**Bead:** xboing-1ka.4

**Context:**

`gun.c` (643 lines) provides the bullet shooting system.  It has tight
X11 coupling (Display/Window on every function), directly references
global `paddlePos`/`fastGun`/`frame`/`noSound`, calls into `ball.c`,
`blocks.c`, and `eyedude.c` for collision checks, and handles block
type-specific damage dispatch.

**Decision:**

Create `gun_system` as a pure C module using the same opaque context
and callback injection patterns as `ball_system`, `block_system`, and
`paddle_system`.

Key design choices:

1. **Callback-based collision dispatch:** 8 function pointers replace
   direct calls to other subsystems.  `check_block_hit` + `on_block_hit`
   abstract the X2COL/Y2ROW grid lookup and block type-specific damage
   (COUNTER decrement, HYPERSPACE/BLACK absorb, special block SHOTS_TO_KILL).
   This separates "does bullet hit something?" from "what happens?"

2. **Collision priority preserved:** ball > eyedude > block, matching
   the loop order in legacy `UpdateBullet()`.  A bullet that hits a ball
   is consumed before eyedude or block checks run.

3. **Environment struct replaces globals:** `gun_system_env_t` carries
   `frame`, `paddle_pos`, `paddle_size`, and `fast_gun` per-update.

4. **Bullet array:** 40 slots with sentinel `xpos == -1`.  Normal mode
   uses only slot 0 (returns early if occupied).  Fast gun mode searches
   all 40 slots, spawning 2 bullets per shot at `paddle_pos ± size/3`.

5. **Tink array:** 40 slots with frame-based expiry (`clearFrame =
   creation_frame + 100`).  Checked every frame (not gated by
   BULLET_FRAME_RATE).

6. **Ammo model:** `set_ammo`, `add_ammo` (clamp at 20), `use_ammo`
   (no-op if unlimited).  Matches legacy `SetNumberBullets` / `IncNumber
   Bullets` / `DecNumberBullets` / `SetUnlimitedBullets`.

**Consequences:**

- Eliminates all X11 dependency from gun/bullet logic.
- Block type-specific damage dispatch moves to the integration layer's
  `on_block_hit` callback, keeping the gun system free of block type
  knowledge.
- The `is_ball_waiting` callback preserves the legacy guard that prevents
  shooting while the ball sits on the paddle.
- Render info queries (`get_bullet_info`, `get_tink_info`) provide
  position data for the integration layer to draw bullet/tink sprites.

### ADR-019: Pure C score display system

**Status:** Accepted
**Date:** 2026-02-25
**Bead:** xboing-1ka.5

**Context:**

`score.c` (234 lines) owns the game score value, multiplier application
(x2/x4 bonus), extra life threshold tracking (every 100k points), and
right-aligned digit rendering into a 224x42 pixel window.  It reads
global `x2Bonus`/`x4Bonus` flags and `score`, calls `DrawOutNumber()`
for rendering, and directly references X11 Display/Window types.

Four pure arithmetic functions are already extracted to `score_logic.c`
(96 lines, 16 characterization tests): `score_apply_multiplier`,
`score_extra_life_threshold`, `score_compute_bonus`, and
`score_block_hit_points`.

**Decision:**

Create `score_system` as a pure C module using the opaque context and
callback injection patterns established by the other system modules.

Key design choices:

1. **Reuses score_logic.c:** Multiplier application and extra life
   threshold calculation delegate to the already-extracted and tested
   functions.  No duplication of arithmetic.

2. **Callback table (2 pointers):** `on_score_changed` notifies the
   integration layer to redraw; `on_extra_life` notifies when a life
   threshold is crossed.  Far simpler than the 8-callback gun system
   because score has no collision dispatch.

3. **Environment struct:** `score_system_env_t` carries `x2_active` and
   `x4_active` flags, passed to `score_system_add()`.  The module never
   caches these values.

4. **Digit layout as pure function:** `score_system_get_digit_layout()`
   is a stateless utility function in the public API that takes a score
   value (not a context) and returns a `score_system_digit_layout_t`
   with digit values and pixel positions.  This matches legacy
   `DrawOutNumber()`'s right-aligned
   rendering: rightmost digit at x=192 (224-32), stride 32px left per
   digit, max 7 digits (9,999,999).

5. **Extra life tracking:** `score_system_set()` resets the threshold
   index without awarding lives (matching legacy `SetTheScore`).
   `score_system_add()` and `score_system_add_raw()` check for threshold
   crossings and fire `on_extra_life` callbacks.

6. **x2 wins over x4:** When both multipliers are active, x2 takes
   precedence (legacy if/else-if bug preserved via `score_apply_multiplier`).

**Consequences:**

- Eliminates all X11 dependency from score management.
- `score_logic.c` is now built as a dedicated `score_logic` static
  library that is linked by both `block_system` (for hit points) and
  `score_system` (for multiplier and threshold), ensuring a single copy
  of the translation unit and avoiding duplicate-symbol issues.
- The digit layout function enables the SDL2 integration layer to render
  score digits without reimplementing the right-alignment math.
- `add_raw()` supports bonus score commits where the multiplier was
  already applied by the caller.

### ADR-020: Pure C level file loading system

**Status:** Accepted
**Date:** 2026-02-26
**Bead:** xboing-1ka.6

**Context:**

`file.c` (643 lines) contains `ReadNextLevel()` which parses level data
files (title, time bonus, 15x9 character grid) and calls `AddNewBlock()`
for each non-empty cell.  It has tight X11 coupling (Display/Window
parameters, `XDestroyRegion` calls via `ClearBlockArray`), reads globals
(`frame`, `debug`, `level`), and directly references the block grid.

The level file format is plain text: line 1 = title, line 2 = time
bonus (seconds), lines 3-17 = 15 rows of 9 characters.  26 distinct
characters map to block types.  80 level files cycle via modular
wrapping.  Background cycling (2→3→4→5→2) is managed per level
transition.

**Decision:**

Create `level_system` as a pure C module using the opaque context and
callback injection patterns established by the other system modules.

Key design choices:

1. **Single callback:** `on_add_block(row, col, block_type, counter_slide)`
   fires for each non-empty cell during parsing.  The integration layer
   calls `block_system_add()` in its callback, keeping level_system
   independent of block_system.

2. **Character mapping as public utility:** `level_system_char_to_block()`
   is exposed so tests can verify the mapping table independently of
   file I/O.  It encodes all 26 character-to-block-type mappings
   including `LEVEL_SHOTS_TO_KILL=3` for special blocks.

3. **Level wrapping as stateless utility:** `level_system_wrap_number()`
   implements the modular formula: `level % 80`, mapping 0 to 80.
   Produces range 1..80 for any positive input.

4. **Background cycling on context:** `level_system_advance_background()`
   cycles 2→3→4→5→2.  Initial state is 1 so the first advance produces
   2, matching legacy `SetupStage()` behavior.

5. **Path resolution delegated:** The caller resolves the absolute file
   path (via `paths_level_file()` or direct construction) and passes it
   to `level_system_load_file()`.  This keeps the parser maximally
   testable — tests pass local file paths directly.

6. **Newline guard:** Legacy code dereferences `strchr(title, '\n')`
   without null check.  The port guards against missing newlines.

**Consequences:**

- Eliminates all X11 dependency from level file parsing.
- The 26-character mapping table and `SHOTS_TO_KILL` dispatch are
  centralized in one switch statement, replacing the scattered if/else
  chain in legacy `ReadNextLevel()`.
- Tests load real level files from the `levels/` directory, providing
  characterization coverage of the actual game data.
- `SaveLevelDataFile()` (the reverse mapping) is not yet ported —
  it belongs to the editor/save-game subsystem.

## ADR-021: Pure C special/power-up system

**Status:** Accepted

**Context:**
Legacy `special.c` (253 lines) manages 7 boolean special flags (sticky,
saving, fastGun, noWalls, killer, x2, x4) plus rendering for an 8th
(reverse, owned by `paddle.c`).  Every public function takes `Display *`
as its first argument.  `ToggleWallsOn()` directly calls
`XSetWindowBorder()` to change the play area border color.
`DrawSpecials()` renders all 8 labels in a 4x2 grid using
`DrawShadowText()` with X11 font metrics.  `RandomDrawSpecials()` is
attract-mode only, randomizing all flags for visual effect.

The 7 specials are consumed by 5 subsystems (ball, paddle, gun, score,
file) via extern globals — tight coupling that prevents testing and
complicates the SDL2 migration.

**Decision:**
Create `special_system.c`/`special_system.h` as a pure C module using
the opaque context pattern established by all prior game systems.

Key design choices:

1. **Callback for wall state change:** The single X11 side effect
   (`XSetWindowBorder`) is replaced by an `on_wall_state_changed`
   callback.  The integration layer translates this to whatever border
   visual the SDL2 renderer uses.

2. **No rendering in the module:** `DrawSpecials()` is eliminated.
   Instead, `special_system_get_labels()` returns an array of
   `special_label_info_t` structs with label text, column X offset,
   row number, and active flag.  The integration layer renders using
   `sdl2_font` + `sdl2_renderer`.

3. **Reverse injected, not owned:** The reverse special is owned by
   the paddle system.  The special system accepts `reverse_on` as a
   parameter to `get_state()`, `get_labels()`, and returns it in the
   randomized state from `randomize()`.  It never stores or toggles
   the reverse flag internally.

4. **Mutual exclusion preserved:** Setting x2 deactivates x4 and vice
   versa, matching `blocks.c:1603-1613` behavior.

5. **Saving persistence preserved:** `special_system_turn_off()` clears
   all specials except saving, matching the intentionally commented-out
   `ToggleSaving` in legacy `TurnSpecialsOff()`.

6. **Attract-mode randomization:** `special_system_randomize()` accepts
   an injectable `rand_fn` for deterministic testing, with fallback to
   `stdlib rand()`.  Uses `(rand() % 100) > 50` matching legacy 49%
   activation probability.

**Consequences:**

- Eliminates all X11 dependency from special/power-up state management.
- All 7 boolean flags are encapsulated in the opaque context —
  consumers read state via `special_system_is_active()` instead of
  extern globals.
- The wall border side effect is cleanly abstracted — `turn_off()`
  correctly fires the callback only when walls were actually off.
- Panel rendering geometry is exported as constants for the
  integration layer but no rendering logic exists in the module.
- 23 CMocka tests cover lifecycle, individual toggles, mutual
  exclusion, turn-off semantics, state queries, labels, and
  attract-mode randomization.

## ADR-022: Pure C bonus tally sequence state machine

**Status:** Accepted

**Context:**
Legacy `bonus.c` (776 lines) implements the end-of-level bonus screen —
a 10-state sequence that tallies coins, level bonus, bullets, and time
bonus with animated counters, then shows a high-score ranking and
transitions to the next level.  Every function takes `Display *display,
Window window` as its first two arguments.  The module reads 13 extern
globals (`score`, `level`, `bonusBlock`, `numBullets`, etc.) and calls
into 5 other modules (`score.c`, `ball.c`, `highscore.c`, `audio.c`,
`file.c`).

Key legacy behavior: `ComputeAndAddBonusScore()` pre-commits all bonus
points to the real score at screen entry — the animated tally is purely
cosmetic.  Save is triggered every `SAVE_LEVEL` (5) levels relative to
starting level.

**Decision:**
Create `bonus_system.c`/`bonus_system.h` as a pure C module using the
opaque context pattern established by all prior game systems.

Key design choices:

1. **Score pre-computation preserved:** `bonus_system_begin()` computes
   the total bonus and fires `on_score_add` immediately, matching the
   legacy pattern where all points are committed before the animation
   starts.

2. **Environment struct replaces globals:** A `bonus_system_env_t`
   snapshot (score, level, starting_level, time_bonus_secs, bullet_count,
   highscore_rank) is passed to `begin()` and stored internally.

3. **Stateless computation exported:** `bonus_system_compute_total()` and
   `bonus_system_should_save()` are pure functions callable without a
   context, enabling direct unit testing of scoring rules.

4. **Coin counting during gameplay:** `inc_coins`/`dec_coins`/`get_coins`/
   `reset_coins` manage the bonus coin count accumulated during play.
   The count is consumed during the bonus sequence animation.

5. **Wait timer pattern:** State transitions use a uniform
   `set_bonus_wait()` mechanism: set `wait_mode` and `wait_frame`, enter
   `BONUS_STATE_WAIT`, and let `do_bonus_wait()` poll the frame counter.
   `BONUS_LINE_DELAY` (100 frames) matches the legacy `BONUSDELAY`.

6. **Finished flag:** `is_finished()` checks a dedicated `finished` flag
   set by `do_finish()`, not the state enum.  This avoids a race where
   the WAIT→FINISH transition would make `is_finished()` true before the
   `on_finished` callback fires.

**Consequences:**

- Eliminates all X11 dependency from bonus sequence management.
- Score computation logic is independently testable as pure functions.
- The 10-state animation is fully deterministic given frame numbers.
- All rendering responsibility is delegated to the integration layer
  via `get_display_score()` and `get_state()` queries.
- 23 CMocka tests cover lifecycle, score computation, coin management,
  save trigger logic, full state machine sequences, and skip behavior.

## ADR-023: Pure C visual SFX state machine

**Status:** Accepted

**Context:**
Legacy `sfx.c` (384 lines) implements 5 visual effects (SHAKE, FADE,
BLIND, SHATTER, STATIC), a BorderGlow ambient animation, and a
FadeAwayArea utility.  Every function takes `Display *display, Window
window`.  SHAKE calls `XMoveWindow()` to physically shift the play
window.  FADE draws black grid lines via `XDrawLine()`.  BLIND and
SHATTER use `XCopyArea()` from the off-screen buffer.  STATIC is an
unimplemented stub (`/* Do somehting in here */`).

Effects are globally gated by `useSfx` and `DoesBackingStore()`.
State is stored in module-static and function-local static variables,
creating hidden state that is never reset on reactivation.

**Decision:**
Create `sfx_system.c`/`sfx_system.h` as a pure C module using the
opaque context pattern.

Key design choices:

1. **No rendering in the module:** The module computes coordinates,
   timing, and tile order.  Query functions (`get_shake_pos`,
   `get_fade_frame`, `get_shatter_tiles`, `get_blind_strips`) return
   data for the integration layer to render.

2. **Callback for window movement:** SHAKE's `XMoveWindow()` is replaced
   by `on_move_window` callback.  `reset_effect()` always fires the
   callback to restore the canonical position (35, 60).

3. **Per-effect state in struct:** Function-local statics are replaced
   by fields in the opaque context, initialized on `set_mode()`.  This
   eliminates the dirty-state bug where interrupted effects leave stale
   locals.

4. **Injectable random function:** `sfx_rand_fn` parameter allows
   deterministic testing of SHAKE offsets and SHATTER tile order.

5. **STATIC preserved as stub:** The placeholder behavior (50-frame
   timer with no drawing) is preserved exactly.

6. **Synchronous effects preserved:** BLIND and SHATTER complete in a
   single `update()` call returning 0, matching legacy behavior where
   the `while` loop idiom at call sites runs exactly once.

7. **BorderGlow as independent animation:** The glow cycles through
   7-step red/green color ramps on a 40-frame interval, independent
   of the effect mode.

**Consequences:**

- Eliminates all X11 dependency from visual effect management.
- Effect state is explicitly initialized on activation, preventing
  stale-state bugs from interrupted effects.
- SHATTER and BLIND tile/strip data is generated on demand via query
  functions, giving the integration layer full control over rendering.
- 22 CMocka tests cover lifecycle, enable/disable, all 5 effect modes,
  BorderGlow animation, null safety, and the FadeAwayArea utility.

## ADR-024: Pure C EyeDude animated character system

**Status:** Accepted

**Context:**
Legacy `eyedude.c` (396 lines) implements an animated character that
walks across the top row of the play area.  It has 6 walk animation
frames per direction, random direction and turn-at-midpoint behavior,
collision detection against the ball, and awards a 10000-point bonus
when hit.  Every function takes `Display *display, Window window`
parameters and directly calls `XCopyArea()` for rendering and `XPM`
for pixmap loading.

State is stored in module-static variables (mode, direction, x/y
position, animation frame, velocity increment, turn flag).  The
character is triggered by external game events via `HandleEyeDudeMode()`
with mode constants (`EYEDUDE_RESET`, `EYEDUDE_WALK`, `EYEDUDE_DIE`).

**Decision:**
Create `eyedude_system.c`/`eyedude_system.h` as a pure C module using
the opaque context pattern.

Key design choices:

1. **State machine with 6 states:** NONE, RESET, WAIT, WALK, TURN, DIE
   match the legacy mode constants.  RESET initializes direction and
   position, WALK advances animation, DIE awards bonus and resets.

2. **Callback table for side effects:** `is_path_clear` (query),
   `on_score`, `on_sound`, `on_message` replace direct calls to
   other legacy modules.

3. **Injectable random function:** `eyedude_rand_fn` parameter allows
   deterministic testing of direction selection and turn probability.

4. **No rendering in the module:** `get_render_info()` returns position,
   animation frame index, direction, and visibility for the integration
   layer to draw.

5. **AABB collision detection:** `check_collision()` implements the same
   axis-aligned bounding box overlap test as legacy
   `CheckBallEyeDudeCollision()`, using half-width/half-height center
   coordinates.

6. **Constants match legacy exactly:** WIDTH=32, HEIGHT=32,
   FRAME_RATE=30, WALK_SPEED=5, HIT_BONUS=10000, WALK_FRAMES=6,
   TURN_CHANCE=30%.

**Consequences:**

- Eliminates all X11 dependency from EyeDude character management.
- Character state is explicitly owned by the opaque context, with no
  module-static or global variables.
- 16 CMocka tests cover lifecycle, reset/path-check, walk animation,
  turn-at-midpoint, collision/death, and null safety.

## ADR-025: Pure C presents/splash screen sequencer

**Status:** Accepted

**Context:**
Legacy `presents.c` (700 lines) implements the startup animation
sequence: Australian flag + earth, author credits ("Justin" / "Kibell"
/ "Presents" bitmaps), stamping the letters X-B-O-I-N-G one at a time,
a sparkle animation, typewriter-style welcome text (3 lines), and a
curtain-wipe clear.  Every function takes `Display *display, Window
window`.  State is stored in module-static and function-local static
variables.  The WAIT state implements a frame-delay timer.

The three typewriter text functions (DoSpecialText1/2/3) are
copy-pasted code differing only in string content and y-offset.
Function-local statics in DoLetters, DoSparkle, and DoClear create
stale-state bugs on re-entry.

**Decision:**
Create `presents_system.c`/`presents_system.h` as a pure C sequencer
module using the opaque context pattern.

Key design choices:

1. **Sequencer, not renderer:** The module advances state and timing.
   Query functions (`get_flag_info`, `get_letter_info`, `get_ii_info`,
   `get_sparkle_info`, `get_typewriter_info`, `get_wipe_info`) return
   position/frame/text data for the integration layer to render.

2. **WAIT state as generic timer:** `set_wait(target, frame)` replaces
   legacy `SetPresentWait()`.  WAIT transitions to `wait_target` when
   `current_frame >= wait_frame`.

3. **Unified typewriter:** The three identical DoSpecialText functions
   are replaced by a single `do_typewriter()` parameterized by line
   index, next state, and delay.

4. **Sound events as data:** `get_sound()` returns the sound name and
   volume for the current frame, rather than calling audio functions.

5. **Callbacks for external queries:** `get_nickname` and
   `get_fullname` callbacks replace direct calls to `GetNickName()`
   and `getUsersFullName()`.

6. **All timing constants exposed:** Frame delays are `#define`
   constants matching legacy values, enabling verification.

**Consequences:**

- Eliminates all X11 dependency from the presents sequence.
- All sub-state (letter index, sparkle frame, typewriter progress,
  wipe position) is owned by the opaque context.
- 18 CMocka tests across 7 groups cover lifecycle, flag state, letter
  stamping, sparkle, typewriter, curtain wipe, skip, and null safety.

## ADR-026: Pure C intro and instructions screen sequencer

**Status:** Accepted

**Context:**
Legacy `intro.c` (472 lines) and `inst.c` (290 lines) implement two
related screens: the intro screen (title + 22 block descriptions +
sparkle animation + devil eyes blink) and the instructions screen
(title + 20-line instruction text + sparkle animation).  Both share
the sparkle star animation pattern and big title bitmap.

Both modules use function-local statics for sparkle state and global
variables for frame timing.  The block descriptions in DoBlocks() are
hardcoded as 22 sequential draw calls with varying x/y offsets.
The instruction text in inst.c is a static string array with NULL
spacers.

**Decision:**
Create a single `intro_system.c`/`intro_system.h` module that handles
both screens, selected by an `intro_screen_mode_t` parameter.

Key design choices:

1. **Two modes, one module:** INTRO mode flows TITLE -> BLOCKS -> TEXT
   -> SPARKLE.  INSTRUCT mode flows TITLE -> TEXT -> SPARKLE (skips
   BLOCKS).  Both share sparkle animation code.

2. **Static data tables:** The 22 block descriptions and 20 instruction
   text lines are const static arrays, replacing hardcoded draw calls.
   Each block entry stores type enum, x/y position, x/y adjustments,
   and description string.

3. **Injectable random function:** `intro_rand_fn` for deterministic
   sparkle position testing.

4. **Timing queries:** `should_blink()` and `should_draw_specials()`
   let the integration layer know when to trigger devil eyes and
   special effect draws, matching legacy `HandleBlink()` and
   `FLASH` interval logic.

5. **End frame offset:** Intro ends at +3000 frames, instructions at
   +7000 frames, matching legacy values.

**Consequences:**

- Eliminates all X11 dependency from both intro and instructions
  screens.
- Block descriptions are data-driven instead of hardcoded draw calls.
- Shared sparkle animation eliminates code duplication between the
  two modules.
- 17 CMocka tests across 7 groups cover lifecycle, both state flows,
  block table, instruction text, sparkle/blink, and null safety.

### ADR-027: Pure C demo and preview screen sequencer

**Status:** Accepted
**Date:** 2026-02-25
**Bead:** xboing-dm8.3

**Context:**
Legacy `demo.c` (343 lines) and `preview.c` (242 lines) implement two
attract-mode screens that share the sparkle animation loop and FLASH
interval logic for specials redraw.  Both use X11 Display/Window
parameters, extern globals, and direct draw calls.  The demo screen
shows a ball trail illustration with descriptive text, then loops in
a sparkle animation.  The preview screen loads a random level and
waits before cycling.

**Decision:**
Create a single `demo_system.c`/`demo_system.h` module that handles
both screens, selected by a `demo_screen_mode_t` parameter.

Key design choices:

1. **Two modes, one module:** DEMO mode flows TITLE -> BLOCKS -> TEXT
   -> SPARKLE(5000) -> FINISH.  PREVIEW mode flows TITLE (loads random
   level via callback) -> TEXT -> WAIT(5000) -> FINISH.  Both share
   sparkle animation and FLASH interval logic.

2. **Static data tables:** The 10 ball trail positions and 5 descriptive
   text lines are const static arrays, replacing hardcoded draw calls.

3. **Injectable random function:** `demo_rand_fn` for deterministic
   level selection and sparkle position testing.

4. **Level loading via callback:** `on_load_level(level_num, user_data)`
   lets the integration layer handle actual level file I/O.

5. **Specials query:** `should_draw_specials()` returns true at FLASH
   intervals (every 30 frames) during SPARKLE and WAIT states,
   matching legacy behavior.

**Consequences:**

- Eliminates all X11 dependency from both demo and preview screens.
- Ball trail and text are data-driven instead of hardcoded draw calls.
- Shared sparkle and FLASH logic eliminates code duplication.
- 15 CMocka tests across 6 groups cover lifecycle, both state flows,
  data tables, sparkle/specials, and null safety.

### ADR-028: Pure C keys and editor controls screen sequencer

**Status:** Accepted
**Date:** 2026-02-25
**Bead:** xboing-dm8.4

**Context:**
Legacy `keys.c` (385 lines) and `keysedit.c` (328 lines) implement two
help screens that share a 5-state machine (TITLE -> TEXT -> SPARKLE ->
FINISH) with identical sparkle animation and 4000-frame end timers.
Both use X11 Display/Window parameters, font metrics, and direct draw
calls.  The game controls screen shows a mouse diagram with arrows
and 20 key bindings in two columns.  The editor controls screen shows
7 lines of instructions and 10 key bindings in two columns.

**Decision:**
Create a single `keys_system.c`/`keys_system.h` module that handles
both screens, selected by a `keys_screen_mode_t` parameter.

Key design choices:

1. **Two modes, one module:** Both GAME and EDITOR modes share the
   same state flow (TITLE -> TEXT -> SPARKLE -> FINISH).  The module
   provides separate data table queries for each mode's content.

2. **Static data tables:** 20 game key bindings, 7 editor info lines,
   and 10 editor key bindings are const static arrays with column
   assignment, replacing hardcoded `strcpy`+draw call sequences.

3. **Blink timing:** Game mode fires blink events at configurable
   intervals.  Editor mode never blinks, matching legacy behavior
   where only `keys.c` calls `HandleBlink()`.

4. **Sound differentiation:** Game finish plays "boing" (transitions
   to keysedit), editor finish plays "warp" (transitions to highscore).

5. **Layout delegation:** Column x positions and spacing constants are
   provided as `#define`s.  Font-dependent y positioning is left to the
   integration layer.

**Consequences:**

- Eliminates all X11 dependency from both keys screens.
- Key bindings are data-driven instead of hardcoded draw call sequences.
- Shared sparkle and state machine eliminate code duplication.
- 16 CMocka tests across 7 groups cover lifecycle, both state flows,
  data tables, sparkle/specials, blink, and null safety.

### ADR-029: Pure C modal input dialogue system

**Status:** Accepted
**Date:** 2026-02-25
**Bead:** xboing-dm8.5

**Context:**
Legacy `dialogue.c` (399 lines) implements a modal text input dialog
with X11 event loop, XPM icon pixmaps, font metrics for text width
checking, and keysym-based character validation.  It has 4 validation
modes and runs its own blocking event loop inside the game.

**Decision:**
Create `dialogue_system.c`/`dialogue_system.h` as a non-blocking
input component that the integration layer drives frame-by-frame.

Key design choices:

1. **Non-blocking design:** Legacy runs its own X11 event loop.  The
   pure C module exposes `key_input()` for the integration layer to
   feed key events, and `update()` to advance state.

2. **ASCII validation:** Validation uses ASCII ranges matching the
   X11 keysym ranges (keysyms equal ASCII for printable characters).
   TEXT: space-z, NUMERIC: 0-9, ALL: space-tilde, YES_NO: yYnN.

3. **Configurable max chars:** `set_max_chars()` replaces the legacy
   `XTextWidth()` pixel check.  Integration layer converts pixel
   budget to character count based on its font metrics.

4. **Cancel vs submit tracking:** `was_cancelled()` reports whether
   the dialogue was dismissed via Escape (cancel) or Return (submit).

5. **Sound events per key:** "click" on valid char, "tone" on buffer
   full, "key" on backspace, matching legacy behavior.

**Consequences:**

- Eliminates all X11 dependency from the dialogue system.
- Non-blocking design integrates with the frame-driven game loop.
- Character validation is unit-testable without X11 keysyms.
- 16 CMocka tests across 7 groups cover lifecycle, state flow,
  all 4 validation modes, backspace/overflow, and null safety.

### ADR-030: Pure C high score display sequencer

**Status:** Accepted
**Date:** 2026-02-25
**Bead:** xboing-dm8.6

**Context:**
Legacy `highscore.c` (1068 lines) combines score file I/O with
display sequencing.  The display portion uses X11 pixmap rendering,
XPM sparkle animations, region-based text layout, and 30+ direct
X11 draw calls.  File I/O is tracked separately under xboing-1fr.

**Decision:**
Create `highscore_system.c`/`highscore_system.h` covering only the
display sequencer — the animation state machine that drives the high
score screen presentation.

Key design choices:

1. **Display only:** File I/O (read/write/lock) is out of scope.
   Score data is injected via `set_table()` with a structured table
   containing master name/text and up to 10 scored entries.

2. **Two sparkle subsystems:** Title sparkle (two stars flanking
   the title with fast/slow delay alternation) and row sparkle
   (walks down score rows, skips empty entries, wraps around).

3. **Score type enum:** GLOBAL vs PERSONAL distinguishes the two
   high score screens.  The `on_finished` callback reports which
   type completed so the integration layer can transition correctly.

4. **Current score highlight:** `set_current_score()` allows the
   integration layer to highlight the player's score in the table.

5. **Standard 4000-frame timing:** Matches the other screen
   sequencers (keys, demo, presents, intro).

**Consequences:**

- Cleanly separates display sequencing from file I/O concerns.
- Title and row sparkle animations are fully testable without X11.
- 14 CMocka tests across 6 groups cover lifecycle, state flow,
  score table data, title sparkle, row sparkle, and null safety.

### ADR-031: Pure C message display system

**Status:** Accepted
**Date:** 2026-02-25
**Bead:** xboing-dm8.7

**Context:**
Legacy `mess.c` (160 lines) manages the single-line message bar in
the play area.  It stores a message, optionally auto-clears after
2000 frames, and reverts to the level name.  All rendering is via
X11 `XClearWindow`, `XTextWidth`, and `DrawTextFast`.

**Decision:**
Create `message_system.c`/`message_system.h` as a pure data module.
The integration layer reads the current text and renders it.

Key design choices:

1. **Data-only module:** No rendering.  The integration layer calls
   `get_text()` and draws it however it likes.

2. **Auto-clear with default:** `set(msg, auto_clear, frame)` stores
   the message and schedules a revert after `CLEAR_DELAY=2000` frames.
   The revert target is `set_default()` (the level name), matching
   the legacy behavior.

3. **Changed flag:** `text_changed()` and the return value of
   `update()` report when the displayed text changes, so the
   integration layer only re-renders when necessary.

4. **Safe string handling:** Uses `strncpy` with explicit null
   termination, matching `MESSAGE_MAX_LEN=1024` (legacy buffer size).

**Consequences:**

- Eliminates all X11 dependency from the message system.
- Auto-clear timing is deterministic and testable.
- 12 CMocka tests across 5 groups cover lifecycle, set/query,
  auto-clear, default message, and null safety.

### ADR-032: JSON-based high score file I/O

**Status:** Accepted
**Date:** 2026-02-25
**Bead:** xboing-1fr.1

**Context:**
Legacy `highscore.c` stores scores in a binary format: a header
struct (`version` + `masterText[80]`) followed by 10 entry structs
with all fields in network byte order (`htonl`/`ntohl`).  File
locking uses `lockf`/`flock`.  The binary format is fragile
(struct padding, byte order, version coupling).

**Decision:**
Create `highscore_io.c`/`highscore_io.h` that reads and writes
high score tables as JSON files.

Key design choices:

1. **JSON format:** Human-readable, no byte order issues, resilient
   to struct layout changes.  Minimal hand-written parser for the
   specific schema (not a general JSON library).

2. **Atomic writes:** Write to `.tmp` file, then `rename()`.  No
   file locking needed — `rename()` is atomic on POSIX.

3. **Reuses `highscore_table_t`:** The in-memory representation is
   the same struct used by `highscore_system.h` for display.  The
   I/O module reads/writes this struct to/from JSON.

4. **Score management:** `highscore_io_insert()` handles sorted
   insertion with shift-down, and `highscore_io_sort()` provides
   bubble sort (adequate for 10 entries).

5. **Parent directory creation:** `highscore_io_write()` creates
   parent directories if needed, supporting XDG data paths.

6. **JSON escaping:** Handles `\`, `"`, and control characters
   in names (quotes in player names are preserved).

**Consequences:**

- Eliminates all `htonl`/`ntohl`/`flock` dependencies.
- Score files are human-readable and editable.
- Round-trip fidelity verified including special characters.
- 18 CMocka tests across 7 groups cover initialization, sorting,
  insert/ranking, write/read round-trips, edge cases, error
  handling, and null safety.

### ADR-033: JSON-based save game I/O

**Status:** Accepted
**Date:** 2026-02-25
**Bead:** xboing-1fr.2

**Context:**
Legacy `file.c` saves game state as a binary `saveGameStruct`
(9 fields written with `fwrite`).  The format has the same issues
as the high score binary format: struct padding, platform byte
order, and version fragility.

**Decision:**
Create `savegame_io.c`/`savegame_io.h` that reads and writes game
state as JSON files.

Key design choices:

1. **Same JSON pattern as highscore_io:** Minimal hand-written
   parser for the specific 9-field schema.  Atomic writes via
   temp file + `rename()`.

2. **Level data out of scope:** Level block data continues to use
   the existing `.data` file format.  This module handles only
   the game state (score, level, lives, paddle, bullets, time).

3. **File lifecycle helpers:** `exists()` and `delete()` support
   the "one save slot" gameplay pattern.

4. **Sensible defaults:** `init()` sets level=1, lives=3,
   paddle_size=50, matching the new-game starting state.

**Consequences:**

- Save files are human-readable JSON.
- Atomic writes prevent corruption on crash.
- 13 CMocka tests across 6 groups cover initialization, round-trips,
  file operations, error handling, edge cases, and null safety.

## ADR-034: TOML-based user preferences file

**Status:** Accepted

**Context:**
Legacy XBoing has no persistent user preferences.  All settings
(speed, control mode, volume, nickname, SFX) are set via command-line
flags on every launch and lost when the program exits.  Compile-time
defines control asset paths but not user preferences.

Users expect a config file at `XDG_CONFIG_HOME/xboing/config.toml`
(typically `~/.config/xboing/config.toml`) that persists preferences
across sessions, with CLI flags overriding config values at startup.

**Decision:**
Create `config_io.c`/`config_io.h` that reads and writes user
preferences as a minimal TOML subset (flat key=value pairs).

Key design choices:

1. **Minimal TOML subset:** Only flat key=value pairs with integer,
   boolean, and basic string types.  No tables, arrays, or datetime.
   Sufficient for 7 preference fields; avoids a TOML library dependency.

2. **Forward-compatible parsing:** Unknown keys are silently ignored.
   Out-of-range values leave defaults in place.  Empty and
   comment-only files are valid (all defaults apply).

3. **Same atomic write pattern:** Temp file + `rename()` consistent
   with `highscore_io` and `savegame_io`.

4. **CLI override by design:** `config_io_read()` populates defaults
   first; the integration layer then applies CLI overrides on top.

5. **Matches `sdl2_cli_config_t` fields:** speed, start_level,
   control (keys/mouse), sfx, sound, max_volume, nickname.  Debug
   and grab are runtime-only flags, not persisted.

**Consequences:**

- User preferences survive across sessions without CLI flags.
- Config file is human-readable and hand-editable TOML.
- 17 CMocka tests across 7 groups cover initialization, round-trips,
  TOML parsing, file operations, error handling, edge cases, and
  null safety.

## ADR-035: cppcheck pass across entire codebase

**Status:** Accepted

**Context:**

cppcheck with `--enable=warning,style,performance,portability` reported
143+ findings across 29 legacy `.c` files, 9 test files, and 33
modernized `src/` files. Findings ranged from genuine bugs (missing
return statements, resource leaks, uninitialized reads, null-pointer
dereferences) to style improvements (const correctness, dead code,
shadow variables) and noise (C89-style variable declarations at
function tops).

**Decision:**

1. **Fix all genuine bugs:** `missingReturn` (2), `resourceLeak` (1),
   `legacyUninitvar` (1), `nullPointerRedundantCheck` (2),
   `charLiteralWithCharPtrCompare` (2).

2. **Fix all style issues that improve code quality:** `const`
   qualifiers on 48 pointers (parameters and locals),
   `unreadVariable` (12), `redundantAssignment` (6),
   `unusedVariable` (2), `shadowVariable` (3), `duplicateBreak` (1).

3. **Suppress intentional patterns with inline comments:**
   `knownConditionTrueFalse` (6 defensive bounds checks in ball.c),
   `nullPointerRedundantCheck` (2 after `ShutDown` which calls `exit`),
   callback signatures that cannot take `const` due to API contracts.

4. **Suppress `variableScope` globally for legacy files:** 66
   findings are all C89 top-of-function declarations. Refactoring
   these is high-risk, low-value churn in code that will be replaced.

5. **Promote legacy cppcheck CI step to strict:** Changed from
   informational (`|| true`) to `--error-exitcode=1`. Added test
   files as a third strict cppcheck step.

**Consequences:**

- All three cppcheck CI steps (modernized, legacy, tests) now enforce
  zero warnings with `--error-exitcode=1`.
- Genuine bugs fixed: 2 missing returns, 1 file handle leak,
  1 uninitialized read, 2 pointer-vs-char comparisons.
- 48 pointer parameters/variables gained `const` qualifiers, improving
  API contracts and catching accidental mutations at compile time.
- Header files updated in lockstep with function signature changes
  (10 headers, plus test stubs).
- `variableScope` suppressed globally for legacy files only;
  modernized code in `src/` has no suppressions for this category.

## ADR-036: clang-tidy pass with .clang-tidy configuration

**Status:** Accepted

**Context:**

clang-tidy with `bugprone-*`, `performance-*`, and targeted
`readability-*` checks reported 136 findings across modernized and
legacy files. Many findings were genuine improvements (missing default
cases, redundant else-after-return, float-precision math functions,
implicit widening casts). Others were C idioms that clang-tidy
incorrectly flagged as bugs (assignment-in-if, branch clones in
state machines, integer division for pixel coordinates).

**Decision:**

1. **Fix all actionable findings:** Added `default: break;` to 28
   switch statements. Removed 10 redundant `else` blocks after
   `return`. Replaced 10 double-precision math calls with float
   variants (`sqrtf`, `atanf`, `sinf`, `cosf`). Fixed 6 integer
   divisions used in float context with explicit casts. Fixed 5
   implicit widening multiplication results. Collapsed 3 duplicate
   switch branches. Fixed 1 misleading indentation. Fixed 1
   `BUFFER_SIZE` macro widening.

2. **Create `.clang-tidy` config:** Enables `bugprone-*`,
   `performance-*`, and four targeted `readability-*` checks.
   Disables 6 checks that conflict with legitimate C idioms:
   `assignment-in-if-condition`, `branch-clone`, `signal-handler`,
   `integer-division`, `easily-swappable-parameters`,
   `narrowing-conversions`, `macro-parentheses`.

3. **Zero NOLINT comments in production code:** All suppressions
   are handled by the `.clang-tidy` config file, not inline comments.
   Only `cppcheck-suppress` comments remain for cppcheck-specific
   findings.

**Consequences:**

- Zero clang-tidy warnings across entire codebase (src/, legacy,
  ball_math.c) with the project `.clang-tidy` configuration.
- `.clang-tidy` config documents each disabled check with rationale.
- Ball physics float precision improved (eliminates unnecessary
  double promotion in 10 math calls).
- All switch statements now have default cases, preventing silent
  fallthrough on unexpected enum values.

## ADR-037: Asset directory resolution for installed binaries

**Status:** Accepted

**Context:**

The .deb produced by PR #91 installed and lintian-cleaned, but the
binary failed immediately when launched outside the source tree
(GNOME launcher, /tmp, $HOME) with `cannot open directory
'assets/images'`.  Two underlying bugs:

1. `assets/images/` was never installed by CMakeLists.txt — only
   levels/, sounds/, fonts/, and docs/ were.  /usr/share/xboing/
   shipped without any image content.
2. Each asset subsystem hardcoded a cwd-relative default path with
   no install fallback: sdl2_texture (`assets/images`), sdl2_font
   (`assets/fonts`), sdl2_audio (`sounds`).  paths.c handled level
   and sound *files* via XDG_DATA_DIRS lookup, but the subsystem
   *base directories* bypassed paths.c entirely.

The asymmetry meant the binary worked from a developer's source-tree
checkout (where ./assets/images exists) and nowhere else.

Three industry patterns considered:

| Pattern | Used by | --prefix override | Notes |
|---------|---------|-------------------|-------|
| Compile-time DATADIR (autotools/cmake default) | Most Debian games — frozen-bubble, supertux, gnubg, openttd | No | Fast, simple. Configure-time prefix is final. `cmake --install --prefix <alt>` doesn't propagate to compile defines. |
| XDG_DATA_DIRS lookup at runtime (freedesktop spec) | GNOME, KDE, GTK/GLib apps, libnotify | Yes (for standard prefixes) | Searches `$XDG_DATA_DIRS` (default `/usr/local/share:/usr/share`) for `<dir>/<app>/<subdir>`. Handles prefix=/usr and /usr/local transparently. |
| readlink /proc/self/exe + relative | Snap, AppImage, Flatpak | Yes (any prefix) | Bundle-relocatable. Overkill for non-bundle apps. |

**Decision:**

1. **Install the missing asset directory.** CMakeLists.txt adds
   `install(DIRECTORY assets/images/)` → `${CMAKE_INSTALL_DATADIR}/
   xboing/images` (PNGs only, *.xcf source files stay in-repo).
2. **Resolve subsystem base directories via XDG_DATA_DIRS first.**
   New helper `paths_install_data_dir(cfg, subdir, buf, bufsize)` in
   paths.c iterates `cfg->xdg_data_dirs` (already populated by
   `paths_init`) for `<dir>/xboing/<subdir>`.  Returns the first
   match that opendir() succeeds on (proves it's a readable
   directory, not just a path that stat()s).  Mirrors the existing
   `resolve_asset()` pattern paths.c uses for level and sound files.
3. **Three-level fallback chain in game_init.c.**  For each of the
   texture, font, and audio subsystems:
   1. `paths_install_data_dir` XDG lookup (handles prefix=/usr,
      prefix=/usr/local, and any prefix the user has added to
      $XDG_DATA_DIRS).
   2. Compile-time `XBOING_INSTALLED_*_DIR` macros from the new
      `include/xboing_paths.h` header (safety net for unusual
      installs not in $XDG_DATA_DIRS).
   3. Cwd-relative source-tree default already in each
      subsystem's `*_config_defaults()` (dev mode).
4. **Compile-time prefix is honored via target_compile_definitions.**
   CMakeLists.txt sets `XBOING_DATA_DIR="${CMAKE_INSTALL_FULL_DATADIR}/
   xboing"` for the xboing target, so the safety-net path tracks the
   configure-time prefix.  Header default of `/usr/share/xboing` is
   the static-analysis / non-CMake fallback only.
5. **Read/write API split for level directory accessors.**  The 1996
   source (`original/editor.c:857-860, 887-931, 912-915`) used a
   single `XBOING_DIR` (default `.`) with subdirs `levels/` and
   `sounds/`, and the `Imakefile` (`original/Imakefile:35-38, 208`)
   set `LEVEL_INSTALL_DIR`, `SOUNDS_DIR`, and did `chmod a+rw` on
   installed data files — a single-dir read/write model.  That model
   is incompatible with modern multi-user Linux installs where system
   data directories (`/usr/share/xboing/levels`) are read-only;
   `chmod a+rw` on shared system files is no longer acceptable.
   The modernized port therefore splits the level directory API into
   three accessors:
   - `paths_levels_dir_readable` — for load operations:
     `XBOING_LEVELS_DIR` env override → `$XDG_DATA_DIRS/xboing/levels`
     (opendir-based readability check) → cwd-relative `"levels"`.
   - `paths_levels_dir_writable` — for editor save operations:
     `XBOING_LEVELS_DIR` env override → `$XDG_DATA_HOME/xboing/levels`
     (directory not required to exist; editor creates it) → cwd-relative
     `"levels"`.
   - `paths_sounds_dir_readable` — for audio load operations (same
     chain as `paths_levels_dir_readable` but for `sounds/`).  No
     writable counterpart — the editor does not write sounds.
   The env override `XBOING_LEVELS_DIR` applies to **both** read and
   write paths, preserving the 1996 single-dir contract for users who
   set it.  The user assumes write-permission responsibility when
   setting this override.
   The old `paths_levels_dir()` and `paths_sounds_dir()` functions are
   removed; no backward-compat shim.
6. **Editor struct and create signature updated.**  `editor_system_t`
   now has `levels_dir_readable[512]` and `levels_dir_writable[512]`
   fields.  `editor_system_create` accepts both.  The load path
   (`do_load_level`, `do_load`) uses `levels_dir_readable`; the save
   path (`do_save`) uses `levels_dir_writable` and calls `mkdir_p`
   before the first write.
7. **`paths_install_data_dir` uses opendir, not stat+S_ISDIR.**  opendir
   succeeds iff the path exists, is a directory, and is read+execute
   accessible — exactly the precondition the subsystem's directory
   scan needs.  stat+S_ISDIR alone wouldn't catch a perms-locked
   dir; the later scan would still fail with a worse error message.
   This check was switched from stat to opendir in an earlier commit
   on this branch.

**Consequences:**

- Installed binary launches correctly from any cwd.  Verified:
  desktop launcher icon, `cd /tmp && xboing`, `xboing` from $HOME.
- `cmake --install --prefix /usr/local` works without recompiling —
  /usr/local/share is in default $XDG_DATA_DIRS, so XDG lookup
  finds the assets at the override prefix.  Same mechanism most
  Debian-packaged GNOME apps rely on.
- Editor save under installed mode writes to `$XDG_DATA_HOME/xboing/
  levels` instead of the read-only `/usr/share/xboing/levels`.  No
  more EROFS failure on first save.
- No regression in dev mode: cwd-relative source-tree paths still
  win when neither XDG lookup nor compile-time fallback succeeds
  (e.g., running `./build/xboing` from a fresh checkout with no
  installed .deb).
- `paths.c` remains pure / testable.  All filesystem-stat calls for
  install-vs-cwd selection live within paths.c's accessors; callers
  receive resolved strings only.
- For unusual prefixes (`/opt/xboing`), users add to $XDG_DATA_DIRS
  themselves.  This matches the standard Linux contract — no app
  handles arbitrary prefixes without env var configuration.

## ADR-038: Save/load v2 — mid-flight resume deviation from original

**Status:** Accepted
**Date:** 2026-06-03
**Bead:** xboing-c-1d0 (savegame v2 implementation), xboing-c-hsg (this ADR)

**Context:**

The original 1996 XBoing (`original/file.c:217-230`) does not resume
a saved game mid-flight.  On `LoadSavedGame` the code calls:

- `ClearAllBalls()` — discard in-flight balls
- `ResetPaddleStart()` — re-center paddle
- `ResetBallStart()` — spawn one new ball on the paddle in
  BALL_CREATE state, running an ~0.7 s birth animation, then
  transitioning to BALL_READY where the ball sits on the paddle
  waiting for the player to press space
- `TurnSpecialsOff()` — clear sticky / fast-gun / walls-off /
  killer / x2 / x4 (per `original/special.c:88-94`)
- `ChangeEyeDudeMode(EYEDUDE_NONE)` — clear the EyeDude state
- `SetReverseOff()` — clear paddle reverse
- `ResetNumberBonus()` — bonus counter cleared
- `ReadNextLevel($HOME/.xboing-savelevel)` — block grid loaded
  from the saved snapshot (`original/file.c:232-237`)

The effect is "restart this level at the saved score/lives, with the
block grid as you left it, but everything else fresh."  Save is also
gated by an in-game `SPECIAL_SAVING` token granted every 5 levels
(`original/bonus.c:243-246`), and a successful save consumes the
token (`original/file.c:305` — *"Only one chance to save buddy"*).

The v2 modern implementation (`docs/specs/2026-05-28-savegame-v2.md`,
`src/savegame_system.c`) restores **full mid-flight state**: the ball
keeps its saved position, velocity, and `BALL_ACTIVE` state; specials,
EyeDude, paddle reverse / sticky, bonus_count are all restored; save
is available anytime via the Z key with no gating token.

When loaded, the modern game resumes with the ball moving immediately.
The original gave the player a small breath (the birth animation and
ready-state wait) before play resumed.

**Decision:**

Keep the v2 "full mid-flight resume" behavior.  Do not add a 500 ms
resume freeze to mimic the original's birth-animation breath.  Do
not gate save behind the SPECIAL_SAVING token.

**Rationale:**

This is the one place in the modernization where we deliberately
deviate from the original 1996 behavior, in exchange for **testing
infrastructure**.  Full mid-flight resume converts the save file
into a general-purpose game-state fixture:

1. **Arbitrary level seed.**  A test can write a `save-info.dat` +
   `save-level.dat` pair representing any specific game state
   (level N, paddle at pixel column P, ball at (x, y) with velocity
   (dx, dy), KILLER mode active, BLACK_BLK at row R col C with
   cooldown offset F) and load that state directly into a real
   `game_ctx_t`.  Without mid-flight resume the test could only
   reach a level via scripted gameplay — minutes of synthetic
   input per test, with brittle dependencies on physics and
   collision evolution across releases.

2. **Automated screenshot generation of deep levels.**  The visual
   fidelity layer (`docs/TESTING.md` Layer 4) captures screenshots
   for LLM-based comparison against `tests/golden/original/`.
   Without the fixture mechanism, capturing a screenshot of "level
   25 with active KILLER + 3 explosions in progress" would require
   either scripting 25 levels of replay (slow, fragile) or hand-
   editing the binary save format every time the schema evolves.
   With v2 the test writes a JSON file with the desired state and
   loads it; the screenshot capture path is unchanged.

3. **Regression isolation.**  When a bug surfaces "ball passes
   through BLACK_BLK after a specific sequence on level 12," the
   reproduction is a save file checked into the repo, not a 12-
   level scripted replay that breaks the moment unrelated physics
   changes.

The cost of the deviation is the ball-moves-immediately feel that
the original didn't have.  The benefit is several orders of
magnitude of test-fixture leverage, and no other modernization
deviation comes close to this ratio.

**Consequences:**

- `savegame_system_capture` / `_restore` are documented in
  `include/savegame_system.h` as pure transforms suitable for
  test fixtures — that wording is load-bearing, not aspirational.
- The save token gating is dropped; Z works whenever the game is
  active.  This is a UX simplification (one less "Not available
  yet!" message) consistent with modern save expectations.
- 14 tests in `tests/test_savegame_system.c` cover the API,
  including 6 corrupted-save rejection tests.  The same fixture
  pattern is available to any future test that needs to start
  from a specific game state.
- The "small breath" behavior is documented as a possible future
  enhancement.  ~10-15 production lines + 1 test would add a
  wall-clock-gated 500 ms freeze after restore without
  compromising the fixture pattern (the test simply pokes
  `ctx->resume_at_ms = 0` to skip the freeze).  Not implemented
  because the testability benefit is the primary motivator and
  the current behavior doesn't impede it.

## ADR-039: Bonus screen visual fidelity — trust the goldens, not the source

**Status:** Accepted (2026-06-06)
**Context:** `xboing-c-hlf` — bonus-screen renderer rewrite.

The original (`original/bonus.c::SetupBonusScreen`) explicitly
calls `DrawBallBorder` (`bonus.c:215`) and `DrawSmallIntroTitle`
(`bonus.c:218`) on `mainWindow` before `XUnmapWindow(playWindow)`
exposes that region.  Static reading of the X11 ordering says
the ball border and XBOING title pixmap should both be visible
on the bonus screen.

The 32 authentic original goldens at
`tests/golden/original/bonus-{1..4}/bonus/`, captured via the
real `CheckGameRules` entry path established by `xboing-c-z0n`,
show neither.  All four scenarios, all eight substates, no chrome.
A maintainer's manual gameplay screenshot (2026-06-06) confirms
independently.

**Decision:** When the captured goldens disagree with what the
original-source static analysis predicts, the goldens are the
authority.  The modern renderer matches what real X11 gameplay
produces, not what the original's draw calls describe.

The likely mechanism — `WindowFadeEffect` (`bonus.c:224`) or
`ClearMainWindow` re-tiling the space background, or X11
`backing-store` semantics, or compositor interaction —
doesn't change the verdict.  Three independent sources of
ground truth converge on "no chrome."

**Consequences:**

- `src/game_render_ui.c::game_render_bonus` does not draw a
  ball border or an XBOING title pixmap.  The `draw_ball_border`
  static helper is removed entirely (no other callers).
- This is the canonical example of the "goldens are the spec"
  rule for visual fidelity work in this repo.  Future deltas
  between original-source and captured behavior are resolved in
  favor of the captured behavior.
- A research artifact at
  `docs/research/2026-06-06-bonus-capture-real-entry.md` and a
  review at
  `docs/reviews/2026-06-06-bonus-renderer-rewrite-review.md`
  record the analysis chain.

## ADR-040: Bonus coin count synced once at mode entry, not per pickup

**Status:** Accepted (2026-06-06)
**Context:** `xboing-c-hlf` — bonus-screen renderer rewrite.

The game has two parallel bonus-coin counters:

- `game_ctx_t::bonus_count` — incremented in
  `src/game_callbacks.c:296` when the player collects a
  `BONUS_BLK`.  The persistence field on the savegame
  (`savegame_data_t::bonus_count`, `include/savegame_io.h:85`).
- `bonus_system_t::coin_count` — the renderer-side accumulator
  that `bonus_system_begin` captures into `initial_coin_count`
  and animates down during the bonus tally.

These are intentionally separate: `game_ctx` is the
gameplay-truth field that persists across the
save/load boundary; `bonus_system` is a stateful renderer.
Before this work, no code synced one to the other in production
— `bonus_system::coin_count` started at 0 and stayed there.
Every bonus screen showed "Sorry, no bonus coins collected"
regardless of how many were actually collected.

**Decision:** Sync `game_ctx::bonus_count` →
`bonus_system::coin_count` once, at `mode_bonus_enter`, before
the call to `bonus_system_begin`.

Alternatives considered:

- **Sync at point of collection** (`game_callbacks.c::cb_block_picked_up`
  also calls `bonus_system_inc_coins`).  Matches the original's
  `IncNumberBonus` pattern.  Rejected because it requires two
  source-of-truth fields kept in sync across every gameplay
  event, and savegame load would need an additional sync step
  anyway.
- **Push `coin_count` into `bonus_system_env_t`** and consume it
  inside `bonus_system_begin`.  Rejected because it would break
  the 9 existing `bonus_system_inc_coins` tests that rely on
  `inc_coins` accumulating into the same field that `begin`
  reads.

The chosen single sync point keeps `bonus_system` testable in
isolation (tests use `inc_coins`; production uses the new
`bonus_system_set_coins` setter).  The ordering constraint —
setter must precede `bonus_system_begin` — is annotated at the
call site with a citation to `bonus_system.c:189, 196` so a
future "clean up the order" pass cannot silently break the
score computation.

**Consequences:**

- New public API `bonus_system_set_coins(ctx, count)` in
  `include/bonus_system.h`.  Guard: `count < 0` is a no-op.
- The setter does not clamp to `BONUS_MAX_COINS` — the original
  doesn't cap `numBonus`, and `bonus_system_compute_total`
  handles the super-bonus threshold internally.
- `bonus_system_inc_coins` remains exclusively a test helper.
- The reset path is unchanged: `ctx->bonus_count` is reset to
  0 by `game_rules_next_level` (`src/game_rules.c:231`) after
  the bonus screen finishes, which is the correct moment.

## ADR-041: Multi-user global high scores via setgid-games + flock

**Status:** Accepted (2026-06-07)
**Context:** `feat/multi-user-global-scores` — shared system-wide
high score table.

The original game (1996) installed setgid `games` and wrote a single
shared global score file at a system path (`/var/games/xboing/scores`
on Debian Policy systems). It used `lockf()` around each insert and
deduplicated by `getuid()` so one player could not dominate the table.

The pre-existing modern build wrote both "global" and "personal" score
files under `$XDG_DATA_HOME/xboing/`, scoped to one Unix user. That
removed the multi-user semantic entirely — every user saw their own
"global" table, and the per-uid dedup was meaningless.

**Decision:** Restore the original's deployment model on modern Linux:

1. **Path.** `paths_score_file_global` returns
   `/var/games/xboing/scores.dat` per FHS Section 11.5. The personal
   path stays at `$XDG_DATA_HOME/xboing/personal-scores.dat` (one
   per-user file, no cross-user contention).
2. **Binary mode.** `/usr/games/xboing` is installed mode `2755`,
   owner `root:games` (Debian Policy 11.5). `debian/rules` uses
   `override_dh_fixperms: dh_fixperms --exclude=usr/games/xboing`
   so `dh_fixperms` does not strip the setgid bit.
3. **Persistent permissions.** `debian/xboing.postinst` registers
   `dpkg-statoverride --update --add root games 2755 /usr/games/xboing`
   so the mode survives package upgrades. The postinst also creates
   `/var/games/xboing/` mode `2755 root:games` (setgid directory so
   files created inside inherit group=games) and seeds an empty
   `scores.dat` mode `0664 root:games`. `debian/xboing.postrm` reverses
   both on purge.
4. **Egid drop.** `sys_priv_init()` (`src/sys_priv.c`) saves the
   elevated egid at startup and immediately drops to the real gid.
   Every file the binary opens during normal play is created with the
   user's primary gid. `sys_priv_elevate` / `sys_priv_drop` wrap the
   brief window around the global file write, restoring egid=games
   only for that write.
5. **Atomic locked insert.** `highscore_io_insert_global_atomic`
   (`src/highscore_io.c`) opens `<scores.dat>.lock` with `O_CREAT`,
   acquires `flock(LOCK_EX)`, re-reads the table from disk under the
   lock, applies per-uid dedup (mirrors `original/highscore.c:721-737`
   but iterates ALL entries with the caller's uid so a hand-edited file
   with duplicates self-heals), runs the standard rank insert with
   strict `>` (matches `original/highscore.c:743`), writes the new
   content **in place** via `ftruncate` + write + `fsync` on the
   existing file (preserves the postinst-set `root:games` inode —
   see Consequences for why temp+rename is wrong here), releases the
   lock. Failure modes (NOT_RANKED, version mismatch, write failure)
   return distinct codes; the caller in `game_modes.c::submit_score`
   logs every non-OK to stderr.
6. **Master text gating.** `master_text` (the boing-master "words of
   wisdom") is written only by the global insert at rank 0. The
   personal table has no master_text concept (matches
   `original/highscore.c:771-790` which has no `SetBoingMasterText`
   call in the PERSONAL branch).

Alternatives considered:

- **Keep XDG-only.** Rejected: the deployment loses the multi-user
  semantic the original was built for; per-uid dedup becomes dead
  code; comparing Jim to Jim is not a leaderboard.
- **fcntl(F_OFD_SETLKW) instead of flock.** Either would work. `flock`
  was chosen because the lock is on a sidecar file, not the data file
  itself, so the well-known flock-vs-NFS surprise does not apply
  (`/var/games/` is local on every deployment we target).
- **System-wide read-only score directory with per-user writes via
  a SUID helper.** Rejected: a setuid root binary is a much bigger
  attack surface than a setgid games binary, and the SUID helper
  doubles the install/upgrade footprint.

**Consequences:**

- Dev mode (`./build/xboing`, no `.deb` installed) cannot write to
  `/var/games/xboing/`. `submit_score` logs the failure to stderr
  but the game continues. `XBOING_SCORE_FILE` is honored as an
  override in **dev / non-setgid** runs (read via `getenv` paths
  before the elevated write), but `paths_init` reads it through
  `secure_getenv` so AT_SECURE — i.e., the packaged setgid-games
  binary — falls back to the hard-coded `/var/games/xboing/scores.dat`.
  This is intentional: honoring an attacker-controlled env value
  in a setgid context would let any local user redirect the
  elevated write to any file the `games` group can touch (security
  finding from PR #145 review). Sysadmins who need to redirect on
  a production install should either patch `paths_score_file_global`
  or use a bind mount.
- The global file is written **in place** (open existing → ftruncate
  → write → fsync), not via temp+rename. The temp+rename pattern
  would create a new player-owned inode, allowing the player to
  edit `/var/games/xboing/scores.dat` directly outside the locked
  dedup path. In-place writing preserves the postinst-set
  root:games / 0664 metadata. Trade-off: a crash mid-write leaves
  a corrupt file (the next successful write replaces it); torn
  reads can't happen because the surrounding `flock(LOCK_EX)`
  serializes writers. Personal table keeps temp+rename — it's
  single-writer per user, atomicity > ownership-preservation.
- `g_games_gid_saved` is file-static in `src/sys_priv.c`; no module
  outside `sys_priv` consumes it.
- A wrong-version file at `/var/games/xboing/scores.dat` (someone
  manually edited it to `"version": 99`) is refused under the lock —
  `highscore_io_insert_global_atomic` returns `HIGHSCORE_IO_ERR_VERSION`
  rather than silently overwriting the legitimate data.
- The 4-cycle review loop on this branch surfaced one subtle bug per
  cycle in this subsystem; future modifications should expect at
  least 2 review iterations before convergence.

## ADR-042: `game_active` is the score-submission gate, not a death sentinel

**Status:** Accepted (2026-06-07)
**Context:** `feat/multi-user-global-scores` — first iteration of the
multi-user highscore work shipped with zero scores being recorded
because `game_active` was cleared before `mode_highscore_enter` could
gate on it.

`ctx->game_active` was originally used by attract-cycle logic to
distinguish "real game in progress" from "demo gameplay running for
the attract loop." Three code paths cleared it:

1. `game_rules.c::game_rules_ball_died` set `game_active = false`
   immediately before `sdl2_state_transition(SDL2ST_HIGHSCORE)`.
2. `game_modes.c::mode_game_enter`'s abort-confirmation branch
   similarly cleared it before transitioning to HIGHSCORE.
3. `game_modes.c::mode_highscore_update` cleared it on the START key
   when transitioning back to INTRO.

When the wisdom-prompt / score-submission logic was added later in
`mode_highscore_enter`, the author gated insertion on
`ctx->game_active && !ctx->score_submitted`. But (1) and (2) had
already cleared `game_active` before the on_enter handler ran.
The insert branch was dead — every game over silently failed to
record a score.

**Decision:** `game_active` is the sentinel for "this entry to
`mode_highscore_enter` is from a real game-over, not from an attract
cycle pressing H." It stays true through:

- `game_rules_ball_died` (no longer clears it)
- `mode_game_enter`'s abort branch (no longer clears it)
- The wisdom dialog round-trip (push → pop → re-enter `mode_highscore_enter`)
- The Q-cancel round-trip (push → pop → re-enter `mode_highscore_enter`)

It is cleared in exactly one place: `mode_highscore_update` on the
START key, when transitioning back to attract (`game_modes.c:957`).

The "GAME OVER" message bar preservation (`mode_highscore_enter`
skipping its `<h>/<H>` label set when `ctx->game_active` is true)
piggybacks on the same gate. Both behaviors collapse into "is this a
real game-over flow?" with one boolean.

Alternatives considered:

- **A new flag `ctx->just_died`.** Rejected: another flag means
  another lifecycle, and the existing `game_active` already carried
  the right semantic — it just needed to stop being cleared
  prematurely.
- **Local `just_submitted` flag in `mode_highscore_enter`.** Tried in
  cycle 1; broke on the third entry to `mode_highscore_enter` (Q-cancel
  during HIGHSCORE) because the local resets every call. Replaced
  with `ctx->game_active` in cycle 2.

**Consequences:**

- `game_rules.c:253-262` no longer clears `game_active`. Comment cites
  this ADR.
- `mode_highscore_enter` submits when `!ctx->score_submitted &&
  ctx->game_active && final_score > 0`. `score_submitted` becomes true
  on first insert; `game_active` carries the death-flow signal across
  dialog re-entries.
- Pressing H from attract never enters the submission branch:
  `game_active` is false during attract (only set true by
  `start_new_game`).
- A future refactor that re-introduces an early `game_active = false`
  in either `game_rules_ball_died` or the abort branch will silently
  break score recording again. The header comment at
  `game_rules.c:game_rules_ball_died` references this ADR.

## ADR-043: Bonus screen renderer reads from captured env, not live `ctx`

**Status:** Accepted (2026-06-07)
**Context:** `feat/multi-user-global-scores` — defense-in-depth after
the `do_finish` multi-fire bug surfaced an ordering trap.

The bonus screen renderer (`src/game_render_ui.c`) draws four pieces
of level-derived data: the "- Level N -" title, the "Level bonus -
level N x 100 = N00 points" line, the "Prepare for level N+1" end
text, and the floppy save-token visibility check. The `bonus_system`
state machine captures a snapshot of game state into `env` at
`bonus_system_begin`; the field `env.level` and `env.starting_level`
are the level numbers at the moment the bonus started.

Before this work, the renderer read `ctx->level_number` and
`ctx->start_level` live on every render frame. That was correct as
long as `game_rules_next_level` (which increments `level_number`)
fired only after the bonus finished. The `do_finish` multi-fire bug
(see ADR below or commit log) made that ordering assumption fragile:
during the bug, `level_number` advanced 5× inside one render tick and
the title "- Level 6 -" appeared after clearing "level 1."

**Decision:** Bonus-screen-rendered level values come from
`bonus_system` accessors that read `env`, not from `ctx`:

- `bonus_system_get_level(ctx->bonus)` → `env.level`
- `bonus_system_get_starting_level(ctx->bonus)` → `env.starting_level`
- `bonus_system_get_highscore_rank(ctx->bonus)` → `env.highscore_rank`
  (rank against the GLOBAL table at the moment of begin, matching
  `original/bonus.c:528-579` / `original/highscore.c:622-640`)

The renderer uses these in every bonus content branch
(`game_render_ui.c:997-1213`). `ctx->level_number` and `ctx->start_level`
are still used in `bonus_system_should_save` style call sites that
fall back to the same env accessors.

The convention: **anything drawn on the bonus screen that depends on
level state comes from the bonus env, never from live `ctx`.**

Alternatives considered:

- **Document the ordering** — leave the renderer reading `ctx` but
  warn future readers. Rejected: the cycle-1 `do_finish` bug exists
  precisely because someone broke an undocumented ordering. A renderer
  that depends on global state at the wrong tick is a class of bug
  the type system can rule out by reading from a frozen snapshot.
- **Snapshot `ctx` into the env at begin and forget the accessors** —
  add `level`, `starting_level`, `highscore_rank` to a render context
  struct that the bonus state machine doesn't own. Rejected: same
  effect with two snapshot owners. The env already owns these.

**Consequences:**

- Three new accessors in `include/bonus_system.h`:
  `bonus_system_get_level`, `bonus_system_get_starting_level`,
  `bonus_system_get_highscore_rank`. All three return 0 / -1 when
  `bonus_system_begin` was never called — render paths are gated to
  MODE_BONUS so this is unreachable in production.
- A unit test
  (`tests/test_bonus_system.c::test_get_highscore_rank_returns_env_value`)
  asserts the env values flow through.
- Visual capture goldens for the bonus screen remain valid: nothing
  about the rendered pixels changed, only the source of the integers
  feeding the format strings.

## ADR-044: Failed level load ends the game via HIGHSCORE, not ShutDown

**Status:** Accepted (2026-06-07)
**Context:** `feat/multi-user-global-scores` — a level data corruption
or missing-file race during `game_rules_next_level` previously caused
an infinite bonus-tally loop.

`original/file.c::SetupStage` calls `ShutDown` (which calls `exit()`)
if `ReadNextLevel` returns False. The original's failure mode is
process termination.

Modern `game_rules_next_level` previously did `level_number++` then
attempted to load the file. On load failure it logged a warning and
returned. By that time the block grid had been cleared, so the next
`game_rules_check` tick saw `!block_system_still_active` and re-fired
the BONUS transition. After bonus completed, the same load-fail path
ran again. The player was stuck in a perpetual "applause / Prepare for
level N+1 / fresh empty level" loop until they killed the process.

**Decision:**

1. **Probe before destruction.** `access(level_path, R_OK)` runs
   before `block_system_clear_all`. If the file is missing or
   unreadable, return early with the grid intact — the player keeps
   playing the level they were on.
2. **Load failure ends the game cleanly.** Once the grid IS cleared
   and `level_system_load_file` still fails (parse error on a readable
   file), the modernized equivalent of `ShutDown` is:
   - `sdl2_audio_play("game_over")`
   - `message_system_set("- Level data corrupt -")` (or
     "- Level data missing -" on the access-fail path)
   - `sdl2_state_transition(SDL2ST_HIGHSCORE)`
3. **Score preservation.** `ctx->game_active` is still true at this
   point (per ADR-042), so `mode_highscore_enter` submits the player's
   score normally. Their game ends in the same way as a natural
   game-over, with their progress recorded.

Alternatives considered:

- **Match the original's `exit()`.** Rejected: killing the process
  loses the score and surprises the player. The original ran inside
  an X11 session where window destruction was a clear signal; the
  modern SDL2 binary should fail gracefully and let the player see
  their game ended.
- **Reload the previous level and continue.** Rejected: the grid is
  already cleared; reloading the same level introduces a new failure
  mode (what if the previous level file is also corrupt?). Better to
  end the game cleanly.
- **Detect corruption earlier in the install pipeline.** A future
  hardening task, but does not help once the file is corrupt at
  runtime.

**Consequences:**

- `game_rules.c::game_rules_next_level` adds `#include <unistd.h>` for
  `access()`. The probe is non-atomic; comment cites the TOCTOU
  assumption (level data is a read-only installed asset, race window
  is empty in practice).
- The "- Level data corrupt -" message stays visible because of the
  ADR-042 "GAME OVER" preservation logic (`mode_highscore_enter` does
  not overwrite when `ctx->game_active` is true).
- No regression test for this path (would require staging a corrupt
  level file under the test's `XBOING_LEVELS_DIR`). A characterization
  test is a candidate for follow-up work.
- The `level_system_advance_background` call moved AFTER the successful
  load (was previously before), so a failed load no longer drifts the
  background cycle out of step with the level number.

## ADR-045: Warp speed velocity table — deviation from 1996 formula

**Status:** Accepted (2026-06-27)
**Bead:** xboing-c-tks

**Context.** The original's per-tick velocity formula
(`alpha = sqrt(MAX_X² + MAX_Y²) / 9 × speed_level ≈ 2.2 × N` px/tick at
`original/ball.c:1168-1196`) and tick interval scaling
(`usleep(1500 × (10-N))` µs at `original/misc.c:107` after `userDelay`
multiplication) combine to a `N / (10-N)` pixels-per-second curve. Total
range from speed 1 to speed 9: **81×**.

The modern port reproduces this formula character-for-character
(`src/ball_math.c:153-193` and `src/sdl2_loop.c:45-47`). The two
research notes that established equivalence:

- `docs/research/2026-06-27-warp-speed-original.md`
- `docs/research/2026-06-27-warp-speed-modern.md`

On 1990s X11 hardware, per-frame work (XSync RTT, `XCopyArea`, event
polling) ate 8–15 ms regardless of `usleep`. That work floor compressed
the high-end speeds: speed 9's nominal 1.5 ms sleep was dwarfed by
~10 ms of real work, so the actual frame rate plateaued. The 81× nominal
range collapsed to roughly 2× in real-world feel — every level was
playable.

Modern SDL2's fixed-timestep accumulator honors the sleep to the
microsecond, and rendering is sub-millisecond. The formula's true 81×
span is now exposed. Empirically (user playtest 2026-06-27):

- Speed 1 (3.56 s vertical crossing): glacial, unplayable.
- Speed 5 (0.40 s): matches original feel.
- Speed 9 (0.044 s): too fast to track.

The original ran more accurately on 1996 hardware than the modern port
runs it on 2026 hardware. The formula was tuned implicitly against the
hardware floor that no longer exists.

**Decision.**

Replace `ball_math_normalize_speed`'s computed `alpha` with a 9-entry
lookup table tuned to a +20% geometric pixels-per-second curve anchored
at speed 5 = original's 1,467 px/s. This is "Candidate B" from the
2026-06-27 design discussion.

```c
/* Pixels per tick at each warp speed, deliberately deviating from the
 * original's 2.2*N formula.  The tick interval scaling
 * (1500*(10-N) µs) is unchanged, so px/sec follows a +20% geometric
 * curve anchored at speed 5 = original's 1467 px/s.  See ADR-045. */
static const float SPEED_ALPHA[10] = {
    0.0f,    /* unused */
    9.55f,   /* 1 → 707 px/sec */
    10.19f,  /* 2 → 849 px/sec */
    10.70f,  /* 3 → 1019 px/sec */
    11.00f,  /* 4 → 1223 px/sec */
    11.00f,  /* 5 → 1467 px/sec (matches original) */
    10.56f,  /* 6 → 1761 px/sec */
    9.51f,   /* 7 → 2113 px/sec */
    7.61f,   /* 8 → 2535 px/sec */
    4.56f,   /* 9 → 3042 px/sec */
};
```

Speed 5 alpha equals the original's `2.2 × 5 = 11.0`. The 1→9 pixels-
per-second span is **4.3×** (vs original's 81×). All alpha values stay
inside `[MIN_DXY_BALL × sqrt(2) ≈ 2.83, MAX_X_VEL ≈ 14]` so neither the
MIN clamp nor the implicit MAX ray-march budget changes.

**Alternatives considered.**

- **Status quo (close bead as won't-fix).** Rejected: user playtest
  confirmed extremes are unplayable on modern hardware. "Authentic
  formula" is not the same as "authentic feel" when the hardware floor
  the formula was tuned against no longer exists.
- **Mild compression (+50% geometric, "Candidate C").** Speed 1 = 2.0 s
  crossing (still slow), speed 9 = 0.078 s (still very fast). Less
  deviation from original but doesn't solve the user's reported pain at
  the extremes.
- **Stronger compression (+30% geometric, "Candidate A").** Speed 1 =
  1.13 s, speed 9 = 0.139 s, 1↔9 span 8.1×. Closer to the original's
  intent but still pushes the extremes into the marginal range. Held in
  reserve if Candidate B feels too compressed in playtest.
- **Change tick rate curve instead of velocity.** Rejected: tick rate
  drives every other clock in the engine (launch guide, block
  animations, sparkle, eyedude). Rescaling it ripples through every
  per-tick subsystem and risks re-breaking the launch guide cadence
  (ADR-013, PR #152). Velocity table is the isolated, reversible
  surface.
- **Raise `MAX_X_VEL` / `MAX_Y_VEL` and recompute everything.**
  Rejected: changes the per-tick collision ray-march budget and would
  invalidate ADR-016 (block collision) and the launch-guide vector
  tables. Out of scope for a calibration fix.
- **Fixed 60 fps tick + new velocity scale.** Rejected: speed 5 anchor
  at 1,467 px/s requires `alpha = 24.5` at 60 fps, exceeding `MAX_X_VEL`
  and changing collision step counts.

**Consequences.**

- `src/ball_math.c::ball_math_normalize_speed` reads `SPEED_ALPHA[N]`
  instead of computing from `MAX_X_VEL` / `MAX_Y_VEL`. The
  `sqrtf(MAX² + MAX²) / 9 * N` line disappears; the rest of the
  normalization (rounding, MIN clamps) is unchanged.
- `MAX_X_VEL`, `MAX_Y_VEL`, `MIN_DX_BALL`, `MIN_DY_BALL` remain at
  their original values (14, 14, 2, 2). Per-axis components after
  normalization still fit the ray-march budget at the new alpha range.
- Tick interval (`SDL2L_TICK_UNIT_US = 1500`) is unchanged. All other
  per-tick clocks (launch guide `% 8`, attract-mode multipliers, block
  animation cadence) are unaffected.
- `tests/test_ball_math.c` characterization tests that pin the old
  formula's output need updating. Update the expected per-speed alpha
  to read the new table; do not pin numeric formulas.
- Save files do not encode velocity directly (per ADR-038 the savegame
  records `dx`, `dy`, `state` — not `alpha`), so this is a
  forward-compatible change. A v1 save loaded after this change gets
  re-normalized to the new table on the first post-load tick.
- **Verification** is by user playtest. Speed 5 must still match the
  observed original behavior. Speeds 1–4 should feel measurably slower
  than speed 5 but playable. Speeds 6–9 should feel measurably faster
  than speed 5 but trackable.
- Reversible: if playtest reveals the +20% curve is wrong, replacing
  the `SPEED_ALPHA[]` values is a one-line change.

## ADR-046: macOS shared high-score path via `/Users/Shared`

**Status:** Superseded by ADR-047 (2026-06-28)

> Superseded: the `/Users/Shared` machine board never shipped. Live
> `brew install --HEAD` testing showed Homebrew sandboxes `post_install`
> and denies writes outside its prefix (`EPERM` on `/Users/Shared`), so the
> formula cannot provision the shared store. Macs are also effectively
> single-user, making a cross-user board pointless. The macOS code from this
> ADR (PR #156) was reverted; see ADR-047. **The original text below is
> retained for historical context only — do not follow its instructions**
> (e.g. creating `/Users/Shared` directories); they no longer apply.

**Context:** `feat/macos-shared-scores` — porting the cross-user
"global" high-score table to a macOS (Homebrew) install.

ADR-041 restored the original's multi-user global score table on Linux:
a setgid-`games` binary writes a single shared file at
`/var/games/xboing/scores.dat` (FHS 11.5), with the per-write egid swap
in `src/sys_priv.c` and the locked atomic insert in
`highscore_io_insert_global_atomic`. That deployment model does not
exist on macOS:

- There is no `games` group/user by default, and no FHS `/var/games`.
- Homebrew installs run **unprivileged** — a formula cannot `setgid`,
  cannot `chown root`, and must not require `sudo`. The setgid integrity
  mechanism is simply unavailable.
- The macOS-sanctioned location for files shared across local users is
  `/Users/Shared` (sticky, world-accessible).

The path literal was hard-coded in `paths_score_file_global`
(`src/paths.c`), so a macOS build wrote (or failed to write) to a
Linux-only path that never exists on a Mac. The bug surfaced as
"words of wisdom" (`master_text`) being unreachable on a single-user
Mac dev build, because `master_text` is written only by the global
insert (ADR-041 §6) and the global insert had nowhere to land.

**Decision:** Select the shared directory at **build time** and keep
`src/paths.c` free of any OS conditional, reusing the exact pattern
established by the AT_SECURE work (PR #150):

1. **CMake is the single source of the OS difference.**
   `CMakeLists.txt` sets `XBOING_GLOBAL_SCORE_DIR` —
   `/Users/Shared/xboing` under `if(APPLE)`, `/var/games/xboing`
   otherwise — and passes it as a compile definition to every target
   that compiles `src/paths.c` (the `paths` library and `test_paths`),
   alongside the existing `XBOING_SECURE_ENV_DEFS`. The per-OS default
   is gated behind `if(NOT DEFINED ...)` so a packager or sysadmin can
   override it at configure time (`cmake -DXBOING_GLOBAL_SCORE_DIR=...`).
2. **`src/paths.c` consumes an opaque macro.**
   `paths_score_file_global` builds `XBOING_GLOBAL_SCORE_DIR
   "/scores.dat"`. No `#ifdef __APPLE__`. A `#ifndef` fallback defines
   the FHS Linux path when CMake does not supply the value, matching the
   `XBOING_DATA_DIR` convention in `xboing_paths.h`. (An earlier draft
   used `#error` here, but that broke the standalone `cppcheck` pass —
   cppcheck receives no `-D`, so the bare macro adjacent to the
   `"/scores.dat"` literal became a syntax error. The fallback keeps the
   translation unit parseable without CMake; the production build always
   overrides the value per-OS, and `test_paths` TC-22/TC-22b guard the
   resolved path.)
3. **No privilege-layer change.** `sys_priv_elevate`/`sys_priv_drop`
   are already no-ops on a non-setgid binary (egid == rgid, so
   `setegid` is inert — `src/sys_priv.c`). The macOS brew binary is
   non-setgid, so `submit_score`'s elevate → write → drop sequence
   works unchanged; on Linux it still swaps to egid=games for the
   write. The integrity mechanism was always optional by construction.
4. **Directory provisioning stays in packaging, not C.** End users
   install via `.deb` or Homebrew — never the Makefile — so the seed
   step belongs in each package's install script, symmetric across
   channels. Linux: `debian/xboing.postinst` (unchanged) creates
   `/var/games/xboing` 2755 root:games and seeds `scores.dat` +
   `scores.dat.lock`. macOS: `packaging/homebrew/xboing.rb`'s
   `post_install` creates `/Users/Shared/xboing` sticky (1777), seeds a
   world-writable (0666) `scores.dat` with the JSON skeleton, and seeds
   an empty world-readable (0644) `scores.dat.lock`. The lock is
   pre-seeded (not left to runtime creation) so a local user cannot
   pre-plant it as a FIFO in the world-writable dir — `O_NOFOLLOW` does
   not reject FIFOs, and the runtime's `O_RDONLY` lock open would block
   forever. 0644 suffices because the runtime only opens the lock
   `O_RDONLY` for `flock`. The C core never `mkdir`s or creates the
   shared scores file
   (`write_table_inplace` has no `O_CREAT` — ADR-041); an unprovisioned
   path degrades to the ADR-041 dev-mode behavior (global write fails,
   logged to stderr, game continues). The seed file is mandatory, not
   optional: without it the first global write opens a nonexistent file
   and fails, leaving the shared table empty (the failure that the
   missing brew formula caused before this ADR).
5. **Test asserts the macro, not a literal.** `test_paths.c` TC-22
   compares against `XBOING_GLOBAL_SCORE_DIR "/scores.dat"` (correct on
   every platform and a guard that `paths.c` consumes the macro). TC-22b
   asserts the macro is a non-empty absolute path — catching an empty
   misconfiguration that TC-22 alone would miss (both sides would
   collapse to `/scores.dat`).

This is "configuration over conditionals": the only place that names an
operating system is `CMakeLists.txt`. `grep` for `__APPLE__`/`__linux__`
across `src/` and `include/` still returns zero hits after this change.

**Alternatives considered:**

- **`#ifdef __APPLE__` in `paths.c`.** Rejected: spreads OS knowledge
  into the C core and breaks the codebase's zero-OS-ifdef discipline.
  The path is a deployment policy, not a code-path difference.
- **`$(brew --prefix)/var/xboing`.** Rejected as the *shared* store:
  the brew prefix (`/opt/homebrew` or `/usr/local`) is owned by the
  installing admin user, so other accounts cannot write — single-admin,
  not multi-user. `/Users/Shared` is the only no-privilege multi-user
  location.
- **Apple Game Center / GameKit leaderboards.** Deferred: requires a
  signed `.app` bundle and network, and the maintainer intends a
  custom cross-OS scoreboard rather than a proprietary per-platform
  service. Out of scope for the brew CLI install.
- **A privileged `.pkg` installer that creates a `_xboing` group.**
  Rejected: reintroduces the setgid footprint Homebrew exists to avoid,
  for a single shared file.

**Consequences:**

- **Weaker integrity on macOS than Linux.** `/Users/Shared/xboing/scores.dat`
  is world-writable, so a local user can hand-edit or delete it. The
  Linux setgid model confined writes to the binary via group ownership;
  there is no no-privilege equivalent on macOS. Accepted for the brew
  channel; a future custom scoreboard (server-side dedup) is the real
  fix. The AT_SECURE guard on `XBOING_SCORE_FILE` still holds: a
  non-setgid brew binary is untainted (`issetugid() == 0`) so the env
  override behaves normally — no regression versus today.
- **Words of wisdom still requires a writable shared table.** This ADR
  makes the shared table *reachable* on macOS (once the dir exists) but
  does not change ADR-041 §6 — `master_text` remains global-only. The
  separate single-user fallback (personal table carries `master_text`
  when no shared table is configured) is tracked independently.
- **Dev runs need the directory.** `./build/xboing` on a Mac will not
  write global scores until `/Users/Shared/xboing` exists and is
  writable; before the brew formula lands, create it manually for
  testing (`mkdir -p /Users/Shared/xboing && chmod 1777
  /Users/Shared/xboing`).
- **Linux is byte-for-byte unchanged** at runtime: `XBOING_GLOBAL_SCORE_DIR`
  evaluates to the same `/var/games/xboing` string the literal used.

## ADR-047: Machine leaderboard is Debian-only; macOS shared board dropped

**Status:** Accepted (2026-06-28)
**Context:** `chore/drop-macos-shared-scores` — fallout from ADR-046's
failed macOS shared board, plus a clearer model of the high-score tiers.

High scores have three distinct tiers, which had been conflated:

- **Personal** — a per-user table, single-writer, no cross-user dedup, no
  boing-master text. Lives under the user's XDG data dir
  (`personal-scores.dat`). Ships on every platform.
- **Machine** — a cross-user table shared by all accounts on one box, with
  per-uid dedup and `master_text`. This is the original 1996 game's
  "global" board (ADR-041).
- **Global** — a cross-machine table behind a network service. Does not
  exist yet.

ADR-046 tried to bring the **machine** tier to macOS via a world-writable
`/Users/Shared/xboing` seeded by the Homebrew formula's `post_install`.
That is unworkable: Homebrew sandboxes `post_install` and refuses writes
outside its prefix (`EPERM`), so the formula cannot provision the store.
And a cross-user board on a single-user Mac ranks the user against
themselves — the same dead end the personal table already is.

**Decision:**

1. **The machine leaderboard ships on the Ubuntu `.deb` channel only** —
   setgid `games` + `/var/games/xboing` + `flock`, exactly as ADR-041
   describes. That code is unchanged.
2. **macOS, Homebrew (macOS *and* Linux/WSL), and any unprivileged install
   get the personal high score only.** No local shared board.
3. **Cross-machine standings are deferred to a future global API
   leaderboard** (ADR-048), which is the right answer for every non-`.deb`
   platform.
4. **The macOS `/Users/Shared` work (PR #156) is reverted** — the
   OS-selected `XBOING_GLOBAL_SCORE_DIR` macro and its CMake/test
   machinery are removed; `paths_score_file_global` returns the
   hardcoded FHS `/var/games/xboing/scores.dat` literal again.
5. **The Homebrew formula is build + install only** — no `post_install`,
   no shared-state provisioning.

**Consequences:**

- On macOS the binary still compiles the `/var/games` global path, which
  does not exist there, so a global-score write fails silently to stderr
  while personal scores work — the pre-ADR-046 behavior. ADR-048's provider
  interface is what later makes the machine board cleanly *absent* on
  non-`.deb` platforms rather than vestigial.
- Homebrew is macOS + Linux/WSL only; there is no native-Windows Homebrew,
  so no Windows machine-board case arises from this channel.
- `xboing-3n1` (a silent global-write failure surfaced during this work)
  remains a real Debian-channel issue and folds into the ADR-048 work.

## ADR-048: Leaderboard provider interface (proposed)

**Status:** Proposed (2026-06-28)
**Context:** ADR-047 leaves the machine board Debian-only and defers
cross-machine standings. A future service needs a clean seam, and the
existing machine board (ADR-041) should slot behind the same seam.

**Decision (direction, not yet implemented):** introduce a leaderboard
provider abstraction with a small vtable and multiple backends, selected
by a single factory. The machine board and the future global board become
two *instances* of one interface; the personal high score stays a separate
store (different semantics).

```c
/* include/leaderboard.h (sketch) */
typedef struct leaderboard leaderboard_t;        /* opaque */

typedef struct {
    unsigned long score, level, game_time, timestamp;
    char name[HIGHSCORE_NAME_LEN];
    const char *master_text;     /* applied only at rank 0; NULL otherwise */
} leaderboard_entry_t;

typedef struct {                 /* dedup key differs by backend */
    unsigned long local_uid;     /* file backends: per-uid dedup (getuid) */
    const char   *account_token; /* api backend: authenticated identity */
} leaderboard_identity_t;

typedef enum {
    LB_OK, LB_NOT_RANKED, LB_UNAVAILABLE, LB_VERSION, LB_IO_ERR
} leaderboard_status_t;

typedef struct {
    const char *name;            /* "posix", "api" */
    leaderboard_status_t (*submit)(leaderboard_t *, const leaderboard_entry_t *,
                                   const leaderboard_identity_t *, int *out_rank);
    leaderboard_status_t (*load)(leaderboard_t *, highscore_table_t *out);
    void (*destroy)(leaderboard_t *);
} leaderboard_ops_t;

leaderboard_t *leaderboard_open(const leaderboard_config_t *cfg);
```

Backends:

- **`file/posix-setgid`** — the Debian machine board; reuses
  `highscore_io_*` (table format, `flock`, dedup, atomic in-place write)
  and `sys_priv` (egid swap). Dedup by `getuid()`.
- **`api`** — the future cross-machine global board; HTTP submit/load,
  identity is an account token with an authenticated submit. This is where
  forgery is actually solved (server-side ranking); the local file board
  stays best-effort.
- The **personal** high score is NOT a provider — it keeps its own simpler
  XDG store.

The factory may return *no machine board* (e.g. unprivileged installs), so
`submit_score` and the high-score screen must tolerate a tier being absent.

**Alternatives considered:**

- **Game Center (macOS).** Deferred, App-Store/`.app`-only. GameKit is an
  Objective-C, async, UI-presenting framework requiring a signed bundle +
  entitlement; it would be a separate provider whose *display* uses Apple's
  native overlay and which drops `master_text`. It rides on a future
  decision to ship a macOS `.app`; out of scope for Homebrew.

**Consequences:**

- Not implemented in this change — tracked as a forward bead. The current
  Debian machine board keeps working through `highscore_io_*` until it is
  refactored behind this interface.

## ADR-049: Sound on by default (deviation from the original)

**Status:** Accepted (2026-06-29)
**Context:** `docs/manpage-sdl2-rewrite` — surfaced while auditing the man
page against the original game.

The original game defaults audio **OFF** (`original/stubs_x11_xboing.c:376`:
`int noSound = 1;`), requiring `-sound` to enable it; the 1996 man page
documents "The default is OFF." The SDL2 port defaults audio **ON**
(`src/sdl2_cli.c`: `cfg.sound = true;`). This is a behavior deviation from
the original that had never been recorded.

**Decision:** Keep the modern default **ON**, and name the constraint per
the project's "preserve original behavior first — deviate only when forced,
and name the constraint" rule.

The original's OFF default was an artifact of 1990s Unix audio: sound
hardware was frequently absent, misconfigured, or required machine-specific
drivers (the original shipped HP/SUN/NetAudio/Soundblaster/RPLAY/DEC
backends), so silence-by-default avoided errors on the common case. SDL2
removes that constraint — it abstracts a working audio device on every
target platform — so the modern, expected behavior is audio on out of the
box. `-nosound` remains for users who want silence. (`-nosfx` is
unrelated — it disables the *visual* special-effects system, not audio.)

**Consequences:**

- `man xboing` documents the default as ON (the man page was rewritten in
  the same change).
- A player on a headless/no-audio host still runs fine: SDL2 audio-init
  failure is non-fatal; this changes the *default intent*, not error
  handling.
- If bit-exact original parity is ever a goal, this is the one intentional
  input-default divergence to revisit; it is isolated to the single
  `cfg.sound` initializer.

## ADR-050: Bonus interstitial predicts placement on the board the player competes on

**Status:** Accepted (2026-06-30)
**Context:** `fix/bonus-rank-placement-prediction` — a player on the
Homebrew/macOS build saw the between-level bonus screen say "You are ranked
1st", then finished at #2.

Two defects combined:

1. **Wrong table.** The interstitial ranked against the **global** table
   (`mode_bonus_enter`), but the player is placed on, and shown, the
   **personal** table at game over. On an unprivileged install (Homebrew,
   dev builds) there is no `/var/games` board, so the global table is
   zero-initialised and `highscore_io_get_ranking` returned rank 1 for any
   score (`score >= 0` against empty entries) — "1st" for everyone.
2. **Display/insert tie-break split.** The display rank used `>=` (ties rank
   ahead) while insertion used `>` (ties don't displace), so even within one
   table an exact tie could show 1st then place 2nd.

**Decision:**

- The interstitial ranks against the board the player will actually be
  placed on: the **global** table when a global board is active (setgid
  deployment or `XBOING_SCORE_FILE` override — original behaviour, preserved),
  otherwise the **personal** table. The single gate
  `sys_priv_global_board_active()` decides this and replaces three
  copy-pasted `sys_priv_is_setgid() || override` checks.
- The displayed rank is computed by `highscore_io_predict_rank()`, which uses
  the same strict-`>` slot scan as `highscore_io_insert` /
  `highscore_io_insert_global_atomic` — both inserts now call it — so the
  predicted rank and the real placement are computed by one function and
  cannot diverge. `highscore_io_get_ranking()` (`>=`) is kept for
  current-standing queries (the post-insert "boing master" sound check),
  with its distinct semantic documented.
- Same-root cleanup: the "words of wisdom" boing-master prompt is now gated
  on `sys_priv_global_board_active()` too. Previously, on an unprivileged
  install `would_be_global_master` returned true against the empty global
  table, so the prompt fired and the collected text was silently discarded
  (there is no global board to store it on).

**Why deviate from the original (always-global bonus rank).** The original
was multi-user Unix and always shipped a populated global highscore file, so
"global rank on the bonus screen" was meaningful and the empty-table case
never arose. The modern unprivileged deployment has no global board, so
ranking the player against the board they actually compete on (personal) is
the faithful intent, not a regression.

**Consequences:**

- On setgid installs, behaviour is unchanged (global rank, global prompt).
- The bonus rank now reflects the player's standing against the board they
  compete on, at the post-bonus score of that level — no more empty-global
  "always 1st". It is a snapshot, not a promise: later levels raise the
  score (so the rank can only improve), and on setgid installs the global
  per-uid dedup or a post-game table switch can still move the final
  placement. The fix removes the systematic over-promise, not every
  possible difference.
- Guarded by unit tests (`predict_rank` incl. a predict-equals-insert
  divergence guard; `sys_priv_global_board_active`) and an integration test
  that seeds a higher personal score and asserts the interstitial reports
  rank 2, not 1.

## ADR-051: Faithful editor cursors from the X11 cursor font

**Status:** Accepted (2026-07-03)
**Context:** `feat/faithful-editor-cursors` — the editor's draw/erase cursors.

The original editor used two X11 cursor-font glyphs: `XC_plus` (draw) and
`XC_pirate` (skull-and-crossbones, erase) — `original/init.c:849,857`, loaded
via `XCreateFontCursor`. SDL2 has no equivalent: `SDL_CreateSystemCursor`
exposes ~12 system cursors and no pirate/skull, so the port mapped both
`SDL2CUR_PLUS` and `SDL2CUR_SKULL` to `SDL_SYSTEM_CURSOR_CROSSHAIR`. Result:
the plus wasn't faithful and the erase cue was invisible (both were the same
crosshair). PR #169 wired the editor to select `SKULL` while erasing, but
selecting a crosshair-that-looks-like-the-plus showed no visible change.

**Decision:** Reproduce the **exact** original cursors from the X.Org `cursor`
bitmap font (`font-cursor-misc`, `cursor.bdf`; MIT/X11). The font stores each
cursor as a monochrome *source* glyph + *mask* glyph, which maps directly onto
the classic `SDL_CreateCursor(data, mask, w, h, hot_x, hot_y)` — no image
conversion, the exact 1996 bits.

- `scripts/gen_cursors.py` extracts `XC_plus` (90/91) and `XC_pirate` (88/89),
  aligns source+mask on a common byte-padded canvas by their BBX offsets, and
  emits `src/sdl2_cursor_bitmaps.h` (data/mask arrays + dimensions + hotspot).
- `sdl2_cursor` builds `PLUS`/`SKULL` with `SDL_CreateCursor` from those
  bitmaps, falling back to the system crosshair if creation fails.

**Why not a redrawn image / `SDL_CreateColorCursor`.** The X font *is* the
authentic source; monochrome source+mask is exactly what `SDL_CreateCursor`
consumes, so it's both faithful and simpler (no PNG/asset, no surface).

**License/provenance.** The X.Org cursor font is MIT/X11; the generated header
and `scripts/gen_cursors.py` record the source and regeneration command.

**Consequences:**

- The editor now shows the real X11 plus (draw) and skull (erase).
- Testable parts are guarded (the generated bitmaps' array sizes match their
  declared dimensions, and `SDL_CreateCursor` accepts them — asset-validity
  unit test; the erase→`SKULL` selection has PR #169's editor integration
  test). The on-screen *appearance* is a manual check — the hardware cursor is
  an OS overlay, not captured by the screenshot pipeline.

## ADR-052: Every mode sets its cursor; plain arrow on menu/attract screens

**Status:** Accepted (2026-07-03)
**Context:** `fix/cursor-state-arrow` — cursor state leaked between modes.

Seven attract/menu mode-enter handlers (intro, instruct, keys, keysedit, demo,
preview, presents) set no cursor, so they inherited whatever the previous mode
left — e.g. entering the instructions screen after the editor showed the
editor's crosshair/plus instead of a normal pointer. The port had also put a
*hand* (`POINT`) on pause/bonus/highscore, which the original didn't.

**Original policy (ground truth).** Only the editor (plus/skull, a hand over
the toolbar, hidden during play-test) and the game (hidden) ever changed the
cursor; every other screen used the plain default arrow.

**Decision.** Make **every mode's enter handler set its cursor explicitly** —
no mode inherits, so leaks are impossible by construction. The cursor-per-
screen policy:

- **Game** (and editor play-test): hidden (`SDL2CUR_NONE`).
- **Editor** (editing): `SDL2CUR_PLUS` (draw) / `SDL2CUR_SKULL` (erase).
- **Everything else** — intro, instructions, keys, keysedit, demo, preview,
  presents, highscore, bonus, pause: the plain arrow (`SDL2CUR_ARROW`, added
  for this — a visible `SDL_SYSTEM_CURSOR_ARROW`), matching the original.

A `set_menu_cursor()` helper centralises the menu choice. `POINT` (the hand)
is retained in the cursor set but no longer used by any screen.

**Consequences:**

- No cursor leaks; the instructions screen shows the arrow whether reached
  fresh or after the editor.
- Guarded by an integration test asserting the cursor is `ARROW` after an
  editor→instructions transition (not the leftover plus), plus the cursor
  unit tests updated for the new `SDL2CUR_ARROW`.

## ADR-053: Attract-screen `space` is once-per-frame; title `space` opens instructions

**Status:** Accepted (2026-07-03)
**Context:** `fix/title-space-to-instructions`.

Two problems, one root cause.

1. **Behaviour:** `space` on the title started the game. The desired flow is
   `space` on the title → the instructions screen (the next attract screen);
   the game is reached from there.
2. **Bug:** a *single* `space` press on boot dropped the player straight into
   the game, skipping the intended screen. `space` (an edge-triggered
   `just_pressed`) was handled in the **per-tick** `mode_*_update` handlers.
   The fixed-timestep loop runs several ticks per visual frame — and the first
   frame runs a large catch-up burst — so one press's edge was consumed by
   several screens in sequence within one frame:
   `PRESENTS → INTRO → INSTRUCT → GAME`. This is the multi-fire anti-pattern
   `docs/TESTING.md` documents ("edge keys go in `game_input_global`, once per
   frame; per-tick `just_pressed` handlers multi-fire"). `c` never had the bug
   because it was already handled once per frame.

**Decision.** Handle attract-screen `space` in `game_input_global` (once per
visual frame, `mode` captured at frame start, so exactly one transition per
press), exactly like the `c`-cycle key. Delete the seven per-tick handlers
(`intro`, `instruct`, `demo`, `preview`, `keys`, `keysedit`, `highscore`).
Mapping:

- **Title (`INTRO`) opens `INSTRUCT`.** Deliberate deviation from the 1996
  original (`main.c:547`, where title `space` opens `MODE_GAME`), at the
  user's request.
- **`INSTRUCT` / `DEMO` / `PREVIEW` / `KEYS` / `KEYSEDIT` start the game.**
- **`HIGHSCORE`** starts a new game, or returns to `INTRO` when shown after a
  game over (`game_active`).
- **`PRESENTS` / `BONUS`:** `space` still fast-forwards that one screen
  (`presents_system_skip` / `bonus_system_skip`) — idempotent, no cascade, so
  it stays per-tick.

**Consequences:**

- Quality improves: seven duplicated per-tick blocks collapse to one handler
  that mirrors the established `c`-cycle pattern; the edge-key policy is now
  applied consistently.
- A single press can never cascade, regardless of tick count.
- Guarded by `test_title_space_goes_to_instructions` and
  `test_title_space_single_press_no_cascade` (one press then 20 ticks stays on
  instructions). Replay bootstraps updated to the two-hop
  title→instructions→game path.

## ADR-054: Attract high-score screen falls back to the personal board when the global board is empty

**Status:** Accepted (2026-07-11)
**Context:** `docs/screen-state-z-spec`; bead `xboing-2wl`.

**Problem.** On the attract auto-cycle the high-score screen binds its display
to `ctx->highscore_request_type`, which defaults to `GLOBAL`
(`src/game_init.c:340`, matching the original `static int scoreType = GLOBAL`,
`original/highscore.c:136`). On an unprivileged install (Homebrew, dev builds)
there is no `/var/games` global board, so `hs_global` is zero-filled and the
attract cycle renders a **blank Hall of Fame** even though the player has real
personal scores. The original never hit this: it installed setgid to a shared
score directory and opened the file `O_CREAT, 0666` (`original/highscore.c:1041`),
so the global board always existed and accumulated scores. Dropping setgid for
modern platforms removed that precondition — the same category of change as
PseudoColor→TrueColor.

**Formal proof.** Modelled in `docs/specs/2026-07-04-screen-state-machine.tex`
(invariant `SafeHighscore`). probcli goal-directed model checking reached the
violating state — `mHighscore ∧ gameActive=false ∧ bGlobal ∧ globalHasData=false
∧ personalHasData=true` — purely by attract-cycling (`Init; Boot; AttractAdvance*`),
a machine-checked counter-example for the reported symptom.

**Decision.** In `mode_highscore_enter`, on the attract path only
(`!game_active`), when the global board is empty
(`highscore_io_count(&hs_global) == 0`) and the personal board has scores, show
the personal board instead. This extends the original's own principle — "don't
show the player an irrelevant board when their own data is more informative"
(`original/level.c:446-449`, `ResetHighScore(PERSONAL)` on a failed global
insert) — to a condition the original's environment never produced. The label
switches to `<H> - Personal Best`, so the display reports what is actually
shown.

**Consequences.**

- Privileged/setgid installs with a populated global board are unaffected
  (global has data → still global). The game-over path keeps its separate
  submit-based fallback (`src/game_modes.c:1134`) and is gated out by
  `game_active`.
- A manual `<h>` (request GLOBAL) toggle is deliberately overridden while the
  global board is empty — never render a blank board when real data exists. A
  future engineer must not "fix" the toggle to force the empty global back on.
- Re-proof: with both entry paths modelled, the negated `SafeHighscore` goal is
  unreachable (138 states, *No counter example found. ALL states visited*).
- Guarded by `test_highscore_attract_falls_back_to_personal`,
  `test_highscore_attract_keeps_populated_global`,
  `test_highscore_attract_both_empty_stays_global`, and `highscore_io_count`
  unit tests. New pure seam: `highscore_io_count`.

## ADR-055: `game_active` is cleared on entering the title, closing the game-over leak into attract

**Status:** Accepted (2026-07-11)
**Context:** `docs/screen-state-z-spec`; bead `xboing-dk8` (SafeAttract).

**Problem.** `game_active` is set at game start and, on a game over, stays true
through the Highscore display (it gates score submission and the "GAME OVER"
message bar — `src/game_modes.c:1150-1156`). Before this change the only place
it was cleared was the Highscore Space handler (`src/game_input.c:415`). Both
other exits from a game-over Highscore — the finish-timer auto-advance
(`highscore_cb_on_finished`) and the C cycle key (`game_input.c:377`) — advanced
to the next attract screen **without** clearing it. So after a game over that
the player let time out (or dismissed with C), `game_active=true` leaked into
Intro and the rest of the attract cycle. The next time the cycle reached
Highscore, its Space handler took the `if (game_active)` branch
(`game_input.c:413`) and returned to Intro instead of starting a game — the
reported "first Space advances the loop, second Space starts the game" symptom.

**Formal proof.** `docs/specs/2026-07-04-screen-state-machine.tex`, invariant
`SafeAttract` (`mode ∈ attractModes ∧ mode ≠ mHighscore ⟹ gameActive=false`).
probcli goal-directed model checking found a 7-step trace to `mIntro ∧
gameActive=true` via `GameOver ; AttractAdvance`.

**Decision.** Clear `game_active` in `mode_intro_enter`. Every attract advance
out of Highscore lands on Intro — `game_callbacks_attract_next(HIGHSCORE) ==
INTRO` — so one clear at the Intro entry closes all three leak paths (timer, C
key, Space-return) at a single site, rather than duplicating the clear across
three modules. Entering the title screen unambiguously means no game session is
active; `mode_game_enter` re-establishes `game_active` when a game actually
starts, so the space→new-game path is unaffected (exit clears, enter sets).

The single-site clear also closes a second latent instance of the same
invariant violation: pressing `E` mid-game (`game_input.c:332`) jumps to the
editor with `game_active` still true, and quitting the editor always returns to
Intro (`game_callbacks.c:1028`, `game_modes.c:1372`) — never back to the
abandoned game. That route leaked the flag before this change too; it now lands
on the same Intro clear.

A broader `mode_highscore` `on_exit` clear was rejected: `on_exit` also fires
when Highscore pushes the "words of wisdom" dialogue, where `game_active` must
persist to finish the deferred score submission on pop-back.

**Consequences.**

- Re-proof: the negated `SafeAttract` goal is unreachable (90 states, *No
  counter example found. ALL states visited*); no non-Highscore attract mode is
  reachable with `game_active=true`.
- Guarded by `test_highscore_autoadvance_clears_game_active`
  (`tests/test_integration_modes.c`, finish-timer path),
  `test_highscore_c_cycle_clears_game_active` and
  `test_highscore_space_return_clears_game_active`
  (`tests/test_keybindings.c`, C key and Space-return). The Highscore Space
  handler's own `game_active = false` (formerly `game_input.c:415`) was removed
  as redundant, making `mode_intro_enter` the single clear site that all three
  tests now regression-guard.

## ADR-056: A failed level load refuses GAME and returns to the title

**Status:** Accepted (2026-07-11)
**Context:** `docs/screen-state-z-spec`; bead `xboing-2y7` (SafeGame).

**Problem.** `start_new_game` (`src/game_modes.c`) set `game_active=true`,
cleared the block grid, then loaded the start level — but ignored the result of
`level_system_load_file` (and only warned on a path-resolution miss). On a
failed load the grid stayed empty, the machine entered `MODE_GAME` anyway, and
on the first tick the unconditional `game_rules_check` (`src/game_rules.c:333`,
"no required blocks remain → BONUS") dropped straight to the bonus screen with
an empty grid. On the brew/macOS build this showed up as: cycle to a level
preview, press space, and get the level-over/bonus screen instead of a game.

**Original behavior.** The 1996 game treated a level-load failure as fatal:
`SetupStage` checked `ReadNextLevel`'s return (`original/file.c:142-146`) and,
on failure, called `ShutDown` → `ExitProgramNow` (`original/init.c:355-362`) —
the process exited with an error message. It never let `gameActive` flip true
or reached the rule check with an unloaded grid.

**Formal proof.** `docs/specs/2026-07-04-screen-state-machine.tex`, invariant
`SafeGame` (`mode=GAME ⟹ blocksLoaded`). probcli goal `mode = mGame &
blocksLoaded = zfalse` was reachable via `StartNewGameFail`.

**Decision.** Preserve the original's guarantee (never enter gameplay with an
unloaded grid), modernise the mechanism (mode-refusal, not process exit — a
crash-to-desktop is worse UX than the terminal-era original and no ADR
authorizes it). `start_new_game` now returns `bool`: on a failed load it logs
the error, leaves `game_active` false, and returns false; `mode_game_enter`
then transitions back to `SDL2ST_INTRO` instead of completing GAME entry. The
model's `StartNewGameFail` now targets `mIntro`.

**Consequences.**

- Re-proof: the negated `SafeGame` goal is unreachable (76 states, *No counter
  example found. ALL states visited*), alongside `SafeAttract` and
  `SafeHighscore` in the same pass.
- Guarded by `test_game_aborts_on_level_load_failure`
  (`tests/test_integration_modes.c`), which forces a deterministic parse
  failure via a corrupt level file in `XBOING_LEVELS_DIR` (the
  `resolve_asset` legacy-override branch short-circuits on `file_exists`).
- Not addressed here: *why* a load might fail on a given install (a packaging
  or path issue) is a separate concern; this ADR only guarantees the state
  machine degrades safely rather than into an empty bonus.

## ADR-057: Editor widens the logical canvas and window in lockstep

**Status:** Accepted (2026-07-11)
**Context:** `docs/specs/2026-07-11-editor-window-width.md`; bead
`xboing-di8`. Full design and verification plan live in that spec; this ADR
records the decision.

**Problem.** In `SDL2ST_EDIT` the modern port kept the fixed gameplay logical
width `SDL2R_LOGICAL_WIDTH = 575` (`include/sdl2_renderer.h`). The editor tool
palette is drawn at `PALETTE_X = 545` with `PALETTE_W = 100` and a highlight
rect out to x=649 (`src/game_render.c`), overflowing the 575px logical canvas
by ~74px — the palette rendered clipped against the window edge (user
screenshot, 2026-07-11).

**Original behavior.** The 1996 game widened the X11 main window by
`EDITOR_TOOL_WIDTH = 120` on editor entry (`original/editor.c:161-164`,
`ResizeMainWindow(oldWidth + EDITOR_TOOL_WIDTH, ...)`) and restored `oldWidth`
on exit (`original/editor.c:381-383`). The palette's `blockWindow` sits at
x=545, width 120 (`original/stage.c:273-274`) — an exact match for the modern
`PALETTE_X`. Xlib has no rescaling: it grew the window in 1:1 pixel space,
top-left anchored, revealing the panel. `EDITOR_TOOL_WIDTH = 120` was already
carried into the modern port (`include/editor_system.h:27`) but never consumed.

**Decision.** Mirror the original, adapted for SDL2's logical-canvas model.
`SDL_RenderSetLogicalSize` applies a single uniform scale
`min(win_w/logical_w, win_h/logical_h)` and letterboxes the excess axis, so
widening logical width *alone* would shrink the play area on screen. Instead,
grow logical width **and** physical window width in lockstep, sized so the
logical→physical scale is provably unchanged: `new_win_w = (new_logical_w *
win_h) / logical_h` — the same operand order used at window creation
(`src/sdl2_renderer.c:100`), making it self-inverting. A new renderer primitive
`sdl2_renderer_set_logical_width` (idempotent; windowed grows the window,
fullscreen changes logical only — a disclosed fullscreen fidelity trade-off)
is called from `mode_edit_enter` (575→695) and a new `mode_edit_exit`
(695→575). `PALETTE_X`/`PALETTE_W` are unchanged — the fix is entirely canvas
size. A secondary bug fixed in the same change: `render_main_background` tiled
using compile-time `SDL2R_LOGICAL_WIDTH/HEIGHT`, leaving the widened panel bare
black; it now queries the renderer's current logical size.

**Consequences.**

- No z-spec: deterministic, stateless geometry (one arithmetic formula applied
  symmetrically on mode enter/exit); `sdl2_state_transition` already guarantees
  exactly one `on_exit`/`on_enter` pair per transition, so no widened state can
  leak into a non-EDIT mode.
- Guarded by 7 unit tests (`tests/test_sdl2_renderer.c`, incl. widen,
  proportional window growth, exact round-trip restore, no-op idempotence,
  NULL/non-positive guards, fullscreen-no-window-change) and 3 integration
  tests (`tests/test_keybindings.c`: INTRO→EDIT=695, EDIT→INTRO=575, and the
  EDIT→GAME→EDIT→INTRO playtest round trip), all headless under
  `SDL_VIDEODRIVER=dummy`.
- Fullscreen editor use shrinks the whole canvas slightly to fit the wider
  aspect ratio inside fixed display bounds — deliberate and documented; the
  windowed case this bead is about is unaffected.
- Out of scope: editor grid-line parity (`xboing-c40`); a future modal dialogue
  wired into the editor would need `SDL2RGN_DIALOGUE`'s hardcoded 575 re-centred
  against 695 (flagged in the spec, no call site exists today).

## ADR-058: Editor erase reachable without a middle mouse button

**Status:** Accepted (2026-07-11)
**Context:** Mission m-2026-07-12-013, bead `xboing-di8`. User decision:
erase must be reachable on modern hardware.

**Problem.** The original editor's erase tool is bound to `Button2`
(`original/editor.c:534-545`) — the middle button of a physical 3-button
Sun/X11 mouse. The modern port carried this forward unchanged
(`src/game_modes.c` `mode_edit_update`, button=2 → erase). Modern trackpads
(Mac) and most 2-button mice have no middle button and no default
middle-click gesture, so erase is unreachable for a large share of users on
current hardware. Draw (`Button1`) and the read-only inspect (`Button3`,
stage 10, `original/editor.c:547-557`) map cleanly to left-click and
right-click and need no change.

**Decision.** Add Shift+left-click as a second path to erase, alongside —
not instead of — middle-click. In `mode_edit_update`
(`src/game_modes.c`), a button-1 press routes to
`editor_system_mouse_button(ctx->editor, x, y, 2, 1)` (the erase case)
instead of `(..., 1, 1)` (draw) whenever `sdl2_input_shift_held(ctx->input)`
is true; a plain left-click still draws. `editor_system_mouse_button`'s
button parameter is the only thing that changes — the function has no
knowledge of which physical button or modifier triggered the call, so no
new code path is added there. Because pressing sets
`ctx->draw_action = EDITOR_ACTION_ERASE`, the existing
`editor_system_mouse_motion` drag call (already unconditional, already
driven by `draw_action` rather than raw button state) continues erasing
under the cursor for as long as the button stays down, exactly matching a
middle-button drag — no separate motion-path change was needed. Shift
detection uses the existing `sdl2_input_shift_held` accessor
(`include/sdl2_input.h`), already exercised for `H`/`h` high-score-type
disambiguation (`src/game_input.c:200`); no new input-layer code was
required. Middle-click erase is retained unchanged for anyone with a
3-button mouse. Right-click inspect is unchanged — faithful to the
original, and this decision does not touch it.

**Consequences.**

- Deliberate, documented modernization deviation, not an infidelity: the
  constraint forcing it is modern input hardware (Mac trackpads, 2-button
  mice), not a change of feel or intent. Erase remains erase; only the
  trigger gained a second binding.
- `xboing.man.in`'s LEVEL EDITOR section documents both erase bindings and
  notes middle-click needs a 3-button mouse.
- Covered by an integration test in `tests/test_integration_editor.c`
  driving the real `mode_edit_update` path: Shift+left-click on an occupied
  cell erases it; a plain left-click (no Shift) on an empty cell still
  draws.
- Out of scope: the grid/palette-border render and the palette hit-test
  (separate mission), and any change to the right-click inspect path.

## ADR-059: Editor async dialogue mechanism

**Status:** Accepted (2026-07-12)
**Context:** Mission `m-2026-07-11-028` / `m-2026-07-12-011` (implementation),
bead `xboing-di8`. Full design in
`docs/specs/2026-07-11-editor-parity.md` section 1; this ADR records
the decision as shipped in `2c0e91b`.

**Problem.** `editor_cb_yes_no` and `editor_cb_input_dialogue`
(`src/game_callbacks.c`, pre-`2c0e91b`) were synchronous stubs — every
yes/no prompt auto-confirmed and every input dialogue fabricated its
answer — because the original's equivalents are genuinely blocking:
`YesNoDialogue` and `UserInputDialogueMessage`
(`original/editor.c:845-846`, `:900-901`, `:942-943`, `:974-975`; the
`y`/`Y`-only accept logic lives in `original/misc.c:376-398`) run a
nested `XNextEvent` loop that does not return until the player
answers. `mode_edit_update` runs once per fixed-timestep tick and must
return every frame so rendering and input polling continue — a
mechanical port of the blocking signature cannot work in that loop.
`editor_system.c`'s own state machine (`do_load`, `do_save`,
`do_set_time`, `do_set_name`, and the `QUIT`/`CLEAR` cases of
`handle_editor_key`) was written assuming the dialogue callback
returns the final answer in the same call, so all of them needed
restructuring, not just the two callback bodies.

**Decision.** Reuse the existing `SDL2ST_DIALOGUE` push/resume pattern
already proven for abort-game, quit, and set-starting-level
(`src/game_input.c`), rather than invent a new mechanism:

- Replace the two synchronous callbacks with fire-and-forget request
  callbacks, `on_request_yes_no_dialogue` / `on_request_input_dialogue`
  (`include/editor_system.h`), returning success/failure so the editor
  can refuse to enter a dialogue state if the integration layer
  couldn't open one.
- Add `EDITOR_STATE_DIALOGUE` to `editor_state_t`, gated the same way
  `EDITOR_STATE_TEST` already gates mouse input.
- Add a private `pending_action` sub-machine (`editor_pending_action_t`,
  internal to `src/editor_system.c`) with one state per in-flight
  prompt (`QUIT_CONFIRM`, `LOAD_CONFIRM`, `LOAD_INPUT`, `SAVE_INPUT`,
  `TIME_INPUT`, `NAME_INPUT`, `CLEAR_CONFIRM`). `LOAD` is the only
  two-step chain — confirm-if-modified, then the level-number input.
- Add `editor_system_dialogue_result(ctx, cancelled, input)`, called by
  the integration layer once a requested dialogue resolves via
  `sdl2_state_pop_dialogue`; it dispatches on `pending_action` and is a
  no-op unless the editor is in `EDITOR_STATE_DIALOGUE`.
- Wire `game_callbacks.c`'s renamed `editor_cb_request_yes_no` /
  `editor_cb_request_input` through `sdl2_state_push_dialogue` +
  `dialogue_system_open` (icon `DIALOGUE_ICON_TEXT` throughout, matching
  the original's `TEXT_ICON` on every editor prompt), and a fourth
  pending flag (`editor_dialogue_pending`) consumed in
  `mode_dialogue_exit`, since the destination after every editor
  dialogue is always `SDL2ST_EDIT`.

**Three integration gotchas found while implementing this design, not
visible to a static read of the spec, and their guards (all in
`src/game_modes.c`):**

1. **`mode_edit_enter` skips reset/init on a dialogue resume.**
   `sdl2_state_pop_dialogue` calls the restored mode's `on_enter` on
   every dialogue close, and the restored mode for every
   editor-originated dialogue is `SDL2ST_EDIT` — so `mode_edit_enter`
   fires after a plain Save just as much as after a genuine editor
   entry. Unconditionally calling `editor_system_reset` and
   `editor_system_init_palette` there would wipe `modified`,
   `level_number`, `level_title`, and the palette selection the
   instant any editor dialogue completes. Guard:
   `if (sdl2_state_previous(ctx->state) != SDL2ST_DIALOGUE)` around the
   reset/init/canvas-widen block.
2. **The QUIT fallback requires `sdl2_state_current == SDL2ST_EDIT`.**
   `mode_edit_update`'s force-exit-to-intro fallback used to fire
   whenever `editor_system_get_state() != EDITOR_STATE_FINISH` after a
   quit key press. Under the new design a successful quit *request*
   leaves the editor at `EDITOR_STATE_DIALOGUE`, not `FINISH` — the old
   condition would kill the just-opened confirm dialogue immediately.
   Fix: also require `sdl2_state_current(ctx->state) == SDL2ST_EDIT`,
   which is already false once the request callback has pushed
   `SDL2ST_DIALOGUE` synchronously.
3. **`mode_edit_exit` skips the canvas-narrow on a dialogue push.**
   `sdl2_state_push_dialogue` calls the *current* mode's `on_exit`
   before switching to `SDL2ST_DIALOGUE`, and sets `in_dialogue=true`
   before that call — so `sdl2_state_is_dialogue(ctx->state)` is
   already true inside `mode_edit_exit` when the exit is a dialogue
   push rather than a genuine quit/playtest exit. Without a guard,
   every editor dialogue would narrow the canvas back to 575px
   immediately, and gotcha 1's resume guard (which correctly skips
   re-widening on a plain round-trip) would then strand the editor at
   the narrow width for the rest of the session — an interaction with
   ADR-057's width fix. Fix: `if (sdl2_state_is_dialogue(ctx->state))
   return;` before the restore-width code. This gotcha was found only
   by tracing the actual push/pop call sequence during implementation,
   not by the static read that produced the spec.

**Consequences.**

- Unsaved-work confirms (quit/load/clear) now really prompt, and a
  cancel aborts the action, matching
  `original/editor.c:1039` (Q), `:1056` (L), `:1086` (C) and
  `original/misc.c:376-398` (`YesNoDialogue`: only `y`/`Y` proceeds).
- `level_system_set_time_bonus` was added (mirroring the existing
  getter) so `do_set_time`'s already-correct call to
  `ctx->cb.on_set_time` has something to write to.
- `editor_cb_on_error` was wired to `message_system_set` (non-sticky)
  for `do_load`/`do_save` failure paths — see ADR-062 for why this is
  a deliberate deviation from the original's fatal-exit behavior on
  the same failures.
- No z-spec: the pending-action sub-machine is confined to one mode
  (`SDL2ST_EDIT` plus the shared `SDL2ST_DIALOGUE`) with a linear
  resume path per action and exactly one two-step chain
  (`LOAD_CONFIRM` → `LOAD_INPUT`); covered by the two integration
  gotchas above (both concrete, both one-line guards) plus integration
  tests, not a formal spec.
- Guarded by 9 new integration tests driving the real
  `mode_edit_update`/`mode_dialogue_update` path (save/load/set-time/
  set-name/clear/quit, confirm and cancel branches).

## ADR-060: In-list palette highlight removed

**Status:** Accepted (2026-07-12)
**Context:** `docs/specs/2026-07-11-editor-parity.md` section 3.2;
bead `xboing-di8`; shipped in `1e54c0e`.

**Problem.** The pre-`1e54c0e` palette renderer drew a yellow
highlight rectangle around the selected swatch in the tool list
(`src/game_render.c`, `PALETTE_W=100` against the actual `120`px
region — the same magic-number mismatch ADR-057 traces to its root).
The original has no in-list selection cue at all:
`SetupBlockWindow` (`original/editor.c:329-369`) draws every swatch
identically regardless of selection state, and the only 1996 feedback
for "what's currently selected" is the separate `typeWindow`'s
"Active:" preview, drawn by `SetCurrentSymbol`
(`original/editor.c:256-268`).

**Decision.** Remove the in-list highlight entirely rather than fix
its width to match the 120px region. Once the "Active:" indicator
exists (this same commit adds it, mirroring `SetCurrentSymbol`), a
second, non-original selection cue in the list itself adds visual
noise the port hasn't earned anywhere else and duplicates information
already shown in the Active: box. jck confirmed at review — a
UI-fidelity call, not a bug fix.

**Consequences.**

- The palette list now renders identically to
  `original/editor.c:329-369`: swatches only, no per-entry decoration.
- Selection feedback is exclusively the "Active:" preview at
  `SDL2RGN_EDITOR_TYPE`, matching the original's single selection-
  feedback mechanism.
- A future engineer proposing to re-add an in-list highlight must
  treat it as a new deviation requiring its own sign-off, not a
  restoration of removed functionality.

## ADR-061: Digit-key and arrow-key palette selectors

**Status:** Accepted (2026-07-12)
**Context:** `docs/specs/2026-07-11-editor-parity.md` section 4.3;
bead `xboing-di8`; shipped in `1e54c0e`'s companion input-handling
change, `src/game_modes.c`.

**Problem/decision to record.** The modern editor binds
`SDL2I_SPEED_1`..`SDL2I_SPEED_9` (keys 1-9) to select palette entries
0-8 directly, and `SDL2I_LEFT`/`SDL2I_RIGHT` to cycle the selection
one entry at a time, wrapping across all entries
(`src/game_modes.c`, palette-selection block in `mode_edit_update`).
`original/editor.c` has no keysym handler for palette selection at
all — the only 1996 selection path is a mouse click on `blockWindow`,
dispatched through `HandleEditorToolBar`
(`original/editor.c:270-305`). This is therefore an **additive**
modern input affordance with no 1996 counterpart, not a port of
existing behavior.

**Decision.** Keep it. Mouse-click selection is preserved unchanged
(`game_render_editor_palette_index_at` backs both the render loop and
the click hit-test, so a click always selects the entry actually
drawn at that pixel); the digit/arrow bindings are added alongside it
as a keyboard-only accessibility improvement, not a replacement.
Recorded here as a deliberate, documented deviation rather than left
implicit, per the audit's minor-3 finding. Index ranges are final now
that the two-column palette (ADR-060's companion geometry change)
ships all 30 entries: digit keys 1-9 reach only column-1 entries 0-8;
arrow-cycling reaches all 30 via modulo wraparound.

**Consequences.**

- No original behavior is removed or altered — mouse selection is
  untouched.
- Documented here so a future audit against `original/editor.c` does
  not flag the digit/arrow bindings as an unexplained fidelity gap.
- If the palette entry count or column layout changes again, this
  ADR's "1-9 reach column 1 only" note should be re-verified, not
  assumed to hold.

## ADR-062: Editor file-error handling shows a message and continues, instead of exiting

**Status:** Accepted (2026-07-12)
**Context:** `docs/specs/2026-07-11-editor-parity.md` section 4.2;
bead `xboing-di8`; shipped alongside ADR-059 in `2c0e91b`.

**Problem.** The original treats an editor file I/O failure as fatal.
`ShutDown(display, 1, "Sorry, invalid level specified.")` on the
initial `editor.data` load (`original/editor.c:193`) and on the `L`-key
reload (`original/editor.c:864`), and
`ShutDown(display, 1, "Sorry, unable to save level.")` on a failed
save (`original/editor.c:918`), all call `ExitProgramNow` — the
process exits. (`original/editor.c:163` and `:382` are genuine
`ErrorMessage` calls, but for an unrelated failure — a window-resize
error on editor entry/exit — not file save/load; they are not part of
this decision.) Before this change, `game_callbacks_editor()` never
assigned `.on_error` at all, so the equivalent modern failure paths
(`do_load`/`do_save` in `src/editor_system.c`) silently did nothing —
neither faithful to the original (no exit) nor useful (no feedback).

**Decision.** Precedent: ADR-056 already established that a modern
mode-refusal is the right modernization of a fatal original failure
(there, a failed level load at game start) — "modernize the mechanism,
not the guarantee." Apply the same principle here: add
`editor_cb_on_error`, wired to `.on_error`, which calls
`message_system_set(ctx->message, message, 0, frame)` — a transient,
non-sticky message — and the editor keeps running. A crash-to-desktop
on a bad save/load is worse UX than the terminal-era original and no
ADR authorizes reintroducing it.

**Consequences.**

- Save/load/playtest-file failures in the editor now surface as a
  message-bar notice instead of silently doing nothing (the pre-ADR
  state) or exiting the process (the original's behavior).
- This is a deliberate, documented fidelity deviation — not a bug —
  consistent with ADR-056's precedent of refusing rather than
  crashing.
- Any future engineer citing `original/editor.c:193`, `:864`, or `:918`
  as justification for "the original shows an error dialog and
  continues" is citing the wrong behavior — those lines are
  `ShutDown` (process exit), not `ErrorMessage`. This ADR is the
  correction of that miscitation, which also appeared in
  `docs/specs/2026-07-11-editor-parity.md` section 4.2 before this
  documentation pass.

## ADR-063: Ammo belt draws the raw count so it can't desync from the bonus

**Status:** Accepted (2026-07-12)

**Context:** A player reported (bug xboing-65h) that under unlimited
ammo the HUD ammo belt showed no bullets, yet firing worked and the
end-of-level bullet bonus rewarded a large number of bullets. A
MAXAMMO block sets `unlimited` and stores the sentinel count
`GUN_MAX_AMMO + 1` (21). Three consumers read that state and
interpreted it differently:

- `game_render_ammo_belt` (`src/game_render.c`) returned early when
  `unlimited` and capped at `GUN_MAX_AMMO` — so the belt drew nothing.
- Firing (`gun_system_shoot`) allows fire while `unlimited`, and
  `gun_system_use_ammo` is a no-op — so the count stays at 21.
- The bonus (`mode_bonus_enter`) reads the raw `gun_system_get_ammo`
  (21) with no unlimited check and no cap.

**Decision:** The belt draws the raw ammo count with no `unlimited`
check and no cap, matching the original `ReDrawBulletsLeft`
(`original/level.c:324-334`), which loops `GetNumberBullets()`
unconditionally. MAXAMMO sets the same 21 sentinel in the original
(`original/blocks.c:1588-1593`), and the original belt draws all 21.
The belt-hide and cap were modern-only regressions with no original
counterpart (jck confirmed: the "Unlimited bullets!" toast is a
transient message, not a HUD indicator the belt-hide paired with). The
bonus was already faithful and is unchanged.

**Formal backing:** `docs/bullet_ammo.tex` is a fuzz-checked Z model of
the three quantities (`actualAmmo`, `displayedAmmo`, `bonusAmmo`). The
as-coded belt rule makes `inBonus ⇒ displayedAmmo = bonusAmmo` fail;
probcli reached the desync region (441 of 486 states excluded by the
property). Under the fixed belt rule `displayedAmmo = actualAmmo` the
property is an invariant preserved by every operation (45/45 states,
all operations covered).

**Consequences:**

- `game_render_ammo_belt_count` is a pure, NULL-safe seam returning the
  raw floored count; both the renderer and the regression tests
  (`test_ammo_belt_count_unlimited_21`,
  `test_ammo_belt_matches_bonus_tally_under_unlimited`) read it, so the
  belt and the bonus can never again disagree without a red test.
- No scoring change: the bonus already awarded the 21-bullet total, as
  the original does (`original/bonus.c:440` clears the unlimited flag
  but never the count).

## ADR-064: The level title is single-source across load, edit, and save

**Status:** Accepted (2026-07-12)

**Context:** Loading a level in the editor, changing a block, and saving
wrote `"Untitled"` over the level's real name (bug xboing-dr1). The
modern port had split the title into two stores that never synced:

- `level_system` title — loaded from the file (line 1), read by the
  gameplay/editor HUD message bar.
- `editor_system.level_title` — set **only** by the manual set-name
  (`n`) command, read by the save (`editor_cb_save_level`).

Neither `mode_edit_enter` nor `editor_cb_load_level` copied the loaded
name into `editor_system.level_title`, so it stayed empty and the save
wrote the `"Untitled"` fallback. Symmetrically, a rename updated only
`editor_system.level_title`, so the HUD/play-test title
(`mode_game_enter` reads `level_system_get_title`) went stale.

The 1996 original had **one** `levelTitle` global (`original/level.c:110`):
the file load wrote it (`original/file.c:345`), set-name edited it
(`original/editor.c:987`), and save read it — one variable, no staleness
possible.

**Decision:** Restore the single-source invariant across the two modern
stores by syncing them at every boundary the original's one global was
touched:

- **Load → editor:** `editor_system_set_level_title` seeds the editor
  title from `level_system_get_title` in both `mode_edit_enter` and
  `editor_cb_load_level`.
- **Rename → level:** `finish_set_name` fires a new `on_set_name`
  callback (mirroring `on_set_time`); `editor_cb_on_set_name` calls the
  new `level_system_set_title` and refreshes the editor message-bar
  sticky, so a rename is visible everywhere immediately.

**Consequences:**

- Save preserves the real name; rename never leaves a stale title on the
  HUD or the next save. Verified by `test_editor_save_preserves_real_level_title`
  and `test_editor_rename_propagates_to_level_system`, which drive the
  real transition/save and rename chains.
- The editor's 25-char name cap is unchanged; all 80 shipped level names
  are ≤ 24 chars, so seeding never truncates real content.
- A separate, pre-existing bug surfaced during review (xboing-nl4): on
  return from play-test, `mode_edit_enter`'s reset zeroes the `modified`
  flag, so the unsaved-work confirm can under-fire. Tracked, not fixed
  here — it does not affect the title.

## ADR-065: Editor play-test detection uses a dedicated flag, not previous-mode inference

**Status:** Accepted (2026-07-12)

**Context:** The modern editor play-test runs the real game loop as
`SDL2ST_GAME` entered from `SDL2ST_EDIT`. Several call sites need to know
"we are logically still in the editor" to suppress real-game behavior
during a test: skip lives depletion and game-over (`game_rules_ball_died`),
skip the level-complete → `SDL2ST_BONUS` transition (`game_rules_check`),
skip the editor reset/reload on return (`mode_edit_enter`), and route
Escape back to the editor (`game_input.c`). The 1996 original got this for
free because `mode` never left `MODE_EDIT` during play-test
(`original/main.c:680`, `editor.c:386`) — one single-source-of-truth
variable read everywhere (`DecExtraLife` `level.c:349`, `CheckGameRules`
call site `main.c:1140`).

**Decision:** Add one `bool game_ctx_t.play_test_active`, set in
`editor_cb_on_playtest_start` (before the `SDL2ST_GAME` transition) and
cleared in `editor_cb_on_playtest_end` (after the `SDL2ST_EDIT` transition
returns). Rejected inferring play-test from `sdl2_state_previous()` /
`saved_mode()`: the existing `game_input.c` Escape heuristic
(`previous == SDL2ST_EDIT`) is the cautionary precedent — a single-slot
value a future inserted mode (dialogue, pause) silently invalidates, as
`mode_edit_enter`'s own `SDL2ST_DIALOGUE`-only guard bug demonstrated. The
flag has exactly one setter and one clearer, both reachable only through
the editor's `P` key, and defaults `false` via `calloc`, so it cannot leak
into a real game. This is the modern equivalent of the original's
`mode == MODE_EDIT` invariant.

**Consequences:**

- The lives/game-over/BONUS guards are `if (... && !ctx->play_test_active)`
  — purely additive, so real games are provably unchanged (verified by
  regression sibling tests). During play-test the ball respawns on loss
  and the board can be cleared without ending, matching the original's
  infinite test harness.
- `game_input.c`'s Escape shortcut and `mode_game_enter`'s branch were
  consolidated onto the flag, retiring the fragile previous-mode reads.
- Because `sdl2_state_transition` runs `on_enter` synchronously, clearing
  the flag *after* the return transition guarantees `mode_edit_enter`'s
  guard still reads `true` on the return — by construction, not timing.

## ADR-066: Editor play-test board round-trip uses in-memory savegame capture/restore

**Status:** Accepted (2026-07-12)

**Context:** The original `SetupPlayTest`/`FinishPlayTest`
(`original/editor.c:587-645`) save the board to a temp file before play
and reload it after, so a test session's block damage (broken blocks,
counter decrements, cooldowns) is undone and the editor resumes exactly
where it was. The modern editor lost this: `mode_edit_enter`'s reset fired
on return and reloaded `editor.data`, live-wiping the in-progress board and
the `modified` flag (bugs xboing-nl4 + xboing-bsz, one shared root cause).

**Decision:** Capture the board on play-test entry and restore it on exit
using the existing pure `savegame_system_capture` / `savegame_system_restore`
functions into `game_ctx_t` snapshot fields, then split `mode_edit_enter`'s
guard so the reset/reload is skipped on a play-test return (the snapshot
already restored the board) while a genuine fresh entry still resets and
reloads. Rejected a `tempnam()`-based file mirror of the original: it is a
deprecated, TOCTOU-prone pattern the warning policy guards against, and the
original needed a file hand-off only to bridge separate global
re-initialization steps the modern port's single shared
`game_ctx_t`/`block_system_t` across `EDIT ⇄ GAME` doesn't have.

**Consequences:**

- The snapshot round-trips `occupied`/`block_type`, `COUNTER_BLK`
  counter/slide, `BLACK_BLK` cooldown, the `RANDOM` flag, and the time
  bonus — so returning to the editor shows the pre-test board, undoing
  in-test damage exactly like `FinishPlayTest`.
- The `modified` flag, `level_number`, and `level_title` survive the
  round-trip; the tool-palette canvas re-widens and the editor cursor
  restores on return (the cursor half of xboing-hay, which also depended
  on removing the game-over hijack).
- The post- vs pre-decrement game-over off-by-one in `game_rules_ball_died`
  (xboing-zpr) and the paddle re-expand on respawn — both pre-existing
  real-game gaps surfaced during this work — are fixed in ADR-067.

## ADR-067: `DeadBall` fidelity, play-test Q, and score-display leak

**Status:** Accepted (2026-07-12)

Three faithfulness corrections found while dogfooding the editor
play-test (ADR-065/066), fixed together rather than deferred.

**1. Ball death matches `DeadBall` (xboing-zpr + paddle re-expand).**
`game_rules_ball_died` decremented lives *then* checked `<= 0`, giving a
3-life game only 3 balls. The original `DeadBall`
(`original/level.c:474-505`) checks `livesLeft <= 0` *before* decrementing
(the decrement lives inside the respawn branch via `DecExtraLife`,
`level.c:500`), so a 3-life game gets **4 balls** — game-over fires on the
death that *finds* lives already 0, not the one that brings it there. The
modern also omitted the paddle re-expand: `DeadBall`'s respawn branch calls
`ChangePaddleSize(PAD_EXPAND_BLK)` twice (`level.c:496-497`), which
saturates to `PADDLE_HUGE` (`original/paddle.c:318-357`) — the forgiveness
mechanic that restores your biggest paddle after every death. Both are now
in `game_rules_ball_died`: pre-decrement game-over, decrement inside the
respawn tail, and `paddle_system_set_size(PADDLE_SIZE_HUGE)` on every
respawn (real game and play-test). The `+2` consolation ammo
(`original/ball.c:1803-1805`) is unchanged. Play-test still never depletes
lives or game-overs (the decrement/game-over stay gated on
`play_test_active`).

**2. Q during play-test does nothing (xboing-3h3).** Q (`SDL2I_QUIT`)
during play-test opened the "Exit XBoing?" quit dialogue. The original's
`EDIT_TEST` key switch (`original/editor.c:992-1030`) handles only
`p`/paddle/shoot and returns before the quit case — Q is swallowed. Added
`!ctx->play_test_active` to the Q gate. Real-game Q is unchanged.

**3. Attract fake-score no longer leaks (xboing-oyt).**
`attract_random_display` writes an incrementing fake score into the single
`score_system` field for an attract-screen flourish (a modern invention).
It leaked into the editor HUD. `mode_edit_enter` now resets the score to 0
with `score_system_set(ctx->score, 0)` — the `SetTheScore(0L)` equivalent
(`original/editor.c:603,629`), which resets both the score and the
extra-life threshold (unlike `set_display`, which is attract-mode-only and
skips threshold tracking). The real-game path was already covered by
`start_new_game`'s `score_system_set(0)` (`original/main.c:944`).

**Consequences:** ball-death fidelity (1) changes every real game (one more
ball, paddle grows on respawn) — jck (author) approved as faithful to
`DeadBall`. All three have regression tests, including the corrected
4-ball / paddle-grow sequence and full-frame Q-in-play-test coverage.

## ADR-068: Asset resolution consults the compiled install prefix

**Status:** Accepted (2026-07-13)

Fresh Homebrew installs on Apple silicon (`/opt/homebrew` prefix)
launched, played sound, but loaded no level — `Warning: could not find
level file: level01.data` (`game_init.c:715`). The bug shipped in
1.0.4/1.0.5/1.0.6.

**Root cause.** Bundled levels install to
`${CMAKE_INSTALL_DATADIR}/xboing/levels` = `/opt/homebrew/share/xboing/levels`
(`CMakeLists.txt:74-80`). But `paths.c` resolved assets via a chain that
never consulted the install prefix: env override → `$XDG_DATA_DIRS` →
`$XDG_DATA_HOME` → cwd. `/opt/homebrew/share` is in **no** default
`$XDG_DATA_DIRS` entry (macOS leaves the variable unset; Homebrew does not
add it), so the bundled levels were unreachable. On Linux the gap is
invisible because `/usr/share` (Debian) and `/usr/local/share` (Intel
Homebrew) are both default `$XDG_DATA_DIRS` entries.

Images, fonts, and sounds survived because each bolts on a compile-time
`XBOING_INSTALLED_*_DIR` fallback at its `game_init.c` call site
(`:379/398/417`). Levels route solely through the `paths.c` levels API,
which lacked that tier — `XBOING_INSTALLED_LEVELS_DIR` was defined
(`xboing_paths.h:38`) but referenced nowhere. Compounding it, the `paths`
static library was compiled **without** `XBOING_DATA_DIR`, so it saw the
`xboing_paths.h` header default `/usr/share/xboing`, not the real prefix.

**Decision.** Add the compiled install prefix as an explicit read tier in
`paths.c`, ranked **after** `$XDG_DATA_HOME` (so a player's editor-saved
level in `~/.local/share` still shadows the shipped copy) and **before**
the cwd dev fallback (so a source-tree run still finds `./levels`). The
prefix is threaded through a new `paths_config_t.install_data_dir` field
populated once from `XBOING_DATA_DIR` in `paths_init_explicit`, rather than
reading the macro inline in the resolvers. This keeps the resolvers
config-pure (no direct macro/`getenv`) and makes the tier unit-testable:
the struct is transparent, so a test overrides `install_data_dir` to any
tmp dir. The `paths` target now compiles with the same
`XBOING_DATA_DIR="${CMAKE_INSTALL_FULL_DATADIR}/xboing"` already on the
`xboing` executable target, so the baked value is the real install prefix.

**Precedence (unchanged for existing platforms):**
`XBOING_LEVELS_DIR`/`XBOING_SOUND_DIR` override → `$XDG_DATA_DIRS` →
`$XDG_DATA_HOME` → compiled install prefix → cwd dev fallback.

**Alternative rejected.** Reading `XBOING_INSTALLED_LEVELS_DIR` inline in
the resolvers (the shape the images/fonts/sounds call sites use) would fix
the bug but leave the tier untestable and the resolvers impure. Routing
images/fonts/sounds through `paths.c` too — collapsing the duplicated
mechanism — is a larger refactor of currently-working code and is tracked
separately, not coupled to this release-blocker.

**Consequences:** fresh Apple-silicon Homebrew installs now load levels.
Linux/Debian and Intel Homebrew are unaffected (they resolve at the
`$XDG_DATA_DIRS` tier as before; the new tier is belt-and-suspenders
there). Regression tests pin the positive resolution, a divergence guard
(empty `install_data_dir` → not found), and the `$XDG_DATA_HOME`-shadows-
prefix precedence.

## ADR-069: Mid-play special-block spawner is throttled like the original

**Status:** Accepted (2026-07-14)

The maintainer reported level 1 playing far harder than the 1996
original — a stream of wall / reverse-paddle / kill-ball / shrink-paddle
blocks appearing in the empty grid holes mid-play. `level01.data` is
byte-identical to the original, so the level layout was not the cause.

**Root cause.** The original sprinkles one bonus/special block into an
empty cell during play (`original/main.c:970-1071`,
`AddSpecialBlock`/`AddBonusBlock` in `original/blocks.c`), throttled two
ways: (1) **one at a time** — a spawn sets `bonusBlock = True` and the
next is neither scheduled nor placed until it clears (`main.c:970,974`);
(2) **auto-expiry** — each spawned block gets
`lastFrame = frame + BONUS_LENGTH` (1500 frames) and is cleared when it
lapses (`blocks.c:1079,1173-1186`). So the original shows a single
transient special every ~15-25 s, ~22% of them nuisances.

The modern port (`src/game_rules.c` `try_spawn_bonus`) copied the
`rand()%27` distribution and `BONUS_SEED=2000` but dropped **both**
throttles: `ctx->bonus_block_active` was read as the one-at-a-time gate
but set `true` nowhere, and spawned blocks got
`last_frame = frame + BLOCK_INFINITE_DELAY` (`block_system.c:452`) so
they never expired. Result: harmful specials spawned on a fixed timer and
accumulated without bound — worst on level 1's mostly-empty grid.

**Decision.** Restore the original throttle exactly (a faithful fix, not
a redesign):

- Set `bonus_block_active = true` and record the spawned cell
  (`bonus_row`/`bonus_col`/`bonus_type`) only when a case actually places
  a block (the `rand()%27` cases 0-24; dynamite and eyedude place no
  persistent block and are excluded, matching the original).
- Gate the `next_bonus_frame` re-arm on `!bonus_block_active`
  (`main.c:970`) so the `BONUS_SEED` interval starts only after the
  current special clears.
- Give the spawned block `last_frame = frame + BONUS_LENGTH` via a new
  `block_system_set_last_frame`; each tick, expire it when
  `frame >= last_frame` (clear the cell) or release the gate without
  touching the grid when the player destroyed/collected it — porting
  `HandlePendingSpecials` and the `bonusBlock = False` finalize points
  (`blocks.c:1173-1186,1604-1838`).

The `rand()%27` distribution, `BONUS_SEED`, point values, and level
layouts are unchanged. jck (original author) verified the restored rhythm
matches 1996 feel.

**Consequences:** at most one transient special on the grid at a time,
appearing on the original cadence and vanishing after `BONUS_LENGTH` if
unhit — level 1 plays as designed. Regression tests
(`tests/test_game_rules.c`) pin the one-at-a-time gate, the
`BONUS_LENGTH` expiry + re-arm, and the `!bonus_block_active` re-arm
guard, each RED-proven against the corresponding mutant. This supersedes
the initial "specials: MATCH" line in the 2026-07-13 gameplay-logic
audit, which examined the special *flags* and missed the spawn throttle.

## ADR-070: Roamer and drop blocks move; direction mapping drops a 1996 bug

**Status:** Accepted (2026-07-15)

The maintainer verified that `ROAMER_BLK` and `DROP_BLK` blocks never
moved in the modern port — a roamer only blinked its eyes in place, and
drop blocks never descended, even with a free adjacent cell (confirmed
by editing a level to isolate a roamer with space). The 1996 original
moves them: roamers wander to adjacent empty cells and drop blocks fall
one row at a time.

**Root cause.** `block_system_advance_animations` only computed a sprite
frame for `ROAMER_BLK` and had no `DROP_BLK` case; the whole movement
handler from `original/blocks.c` (`HandlePendingAnimations`, roamer
`:1364-1421`, drop `:1448-1474`, `CheckAdjacentBlocks` `:1220-1256`) was
never ported. The `next_frame`/`last_frame`/`drop` fields existed on each
block but were dead state.

**Decision.** Port the movement handler faithfully into a new
`block_system_update_movement`, called once per tick from
`mode_game_update` with the live ball positions. A roamer runs two
rand-scheduled timers — an eye timer (`ROAM_EYES_DELAY=300`) that
re-rolls the eye/direction, and a move timer (`ROAM_DELAY=1000`) that
hops one cell in the current direction if the target passes the adjacency
check (in bounds; empty; not exploding; off the bottom three rows
(destination row r rejected when r+1 >= MAX_ROW-2); no ball in the
cell), else waits. Drop blocks descend one row on a `DROP_DELAY`
(1000) timer under the same check. A single forward scan with
future-scheduled timers on relocated blocks guarantees a block moves at
most once per tick.

**Deliberate deviation from the original.** The 1996 move-direction line
is `d = bonusSlide + 1` (`original/blocks.c:1377`); `bonusSlide == 4`
produces `d == 5`, which falls through the `switch` to a `default` that
leaves the direction offsets `r1`/`c1` at **stale values from a
previously-processed block** (they are declared once at function scope).
That is an accidental C scoping bug — scan-order-dependent, effectively
undefined — not a design choice, so it is **not reproduced**. Instead the
five rolled values map to real directions: `0→left, 1→right, 2→up,
3→down` (matching the original for `0-3`) and `4→left` (wrapped onto `0`).
This preserves the original's key property — **every move-timer firing
attempts a real move** (an earlier cut that treated the neutral value as
"no move" cut roamer mobility ~20% on dense levels, which the author
rejected as a perceptible pacing regression) — while dropping the
undefined stale-variable behavior. The eye-sprite/move-direction
one-frame offset in the original is not preserved bit-for-bit: the eye
frame re-rolls far more often than the move timer fires, so the
correlation is imperceptible in play (author's ruling).

**Consequences:** roamers wander and drops descend on ~15 levels that use
them, restoring the intended difficulty; both stay off the bottom two
rows and never spawn onto a ball. jck (author) approved the port and the
direction-mapping deviation as faithful-in-spirit. Regression tests pin
the movement, the adjacency constraints, and the blocked-waits behavior.

## ADR-071: Gameplay frame→tick mapping is 1:1; the ~22.5 s ball auto-launch is faithful, not a bug

**Status:** Accepted (2026-07-16)

The maintainer observed the ball auto-launches (fires off the paddle
without a keypress) after ~22–25 s, and it *felt* far too long — the
suspicion was a ~5× frame-rate calibration bug, the same class as the
open `PADDLE_VELOCITY` deviation. An investigation
(`docs/research/2026-07-16-frame-tick-calibration.md`, mission
m-2026-07-16-014, jck-verified) was commissioned to quantify a suspected
frame→real-time stretch across all frame-count timers.

**Finding: there is no stretch — the behavior is faithful.** The
modern gameplay logic tick and the original's in-game frame are **both
7.5 ms at default speed**:

- Modern: `tick_interval = SDL2L_TICK_UNIT_US × (10 − speed_level)` (the
  macro `SDL2L_TICK_UNIT_US = 1500`; `speed_level` is the 1–9 warp level,
  not the original's runtime `speed` global); at
  `SDL2L_DEFAULT_SPEED = 5` → 7500 µs = 7.5 ms/tick
  (`src/sdl2_loop.c:45-47`, `include/sdl2_loop.h:35,39`).
- Original: `SetUserSpeed(5)` sets `userDelay = 5`
  (`original/init.c:529,916`); in-game `SetGameSpeed(FAST_SPEED=5)`
  computes `speed = delay × userDelay = 5 × 5 = 25`
  (`original/main.c:155-160`, `FAST_SPEED` at
  `original/include/main.h:81`); the loop
  calls `sleepSync(display, 25)` → `usleep(25 × 300) = 7500 µs` = 7.5 ms
  per iteration (`original/misc.c:102-108`, `original/main.c:1876`).

`BALL_AUTO_ACTIVE_DELAY = 3000` (`include/ball_types.h:41`, matching
`original/include/ball_types.h:41`) against an **ungated**
`frame == nextFrame` check (`original/ball.c:2068`) therefore elapses in
`3000 × 7.5 ms ≈ 22.5 s` in the **1996 original too**. The "5× too slow"
premise came from misreading `sleepSync`'s argument as the *speed level*
(5 → 1.5 ms) instead of the computed runtime `speed` global
(25 → 7.5 ms). Two prior committed audits
(`docs/research/2026-06-27-warp-speed-modern.md`,
`docs/audits/2026-07-13-gameplay-logic-parity.md`) independently used the
same 7.5 ms / `speed = 25` baseline.

**Why gameplay has no `ATTRACT_FRAME_MULTIPLIER`.** The 6× multiplier
(`src/game_modes.c`) exists only because *non-*`MODE_GAME` screens ran a
fixed, speed-independent `sleepSync(display, 3)` (~900 µs) in the
original; attract therefore ticked ~6× faster than gameplay and the port
compensates. `MODE_GAME` was always driven by the `speed`-derived 7.5 ms
rate in both trees, so it correctly needs no multiplier — adding one
would *create* a deviation, silently re-timing every faithfully-matched
gameplay constant.

**Decision.** Keep the ~22.5 s auto-launch and the 1:1 gameplay
frame→tick mapping unchanged. `BALL_AUTO_ACTIVE_DELAY` is a deliberately
large *safety-net fallback* (so a ready ball never auto-fires while the
player is still lining up aim), not a pacing device, and it is faithful
to the original. A shorter auto-launch (e.g. 3–5 s) is a legitimate
modern quality-of-life change but a **deliberate deviation** — a
single-constant edit (`BALL_AUTO_ACTIVE_DELAY` → ~400 for 3 s / ~665 for
5 s, scoped to `include/ball_types.h:41` and `src/ball_system.c:569,910`)
requiring its own ADR and jck sign-off, **not** a bug fix. The maintainer
elected to keep it faithful.

**Explicitly rejected:** a gameplay frame multiplier, and any global
rescale of ported-1:1 frame constants. Both presuppose a systemic stretch
that does not exist and would regress every confirmed-faithful constant
(ball movement, block explosion delays, bonus/special spawn odds, and the
DEATH_BLK wink of ADR-adjacent PR #192 — faithful at 800/1100 ticks =
6.0 s / 8.25 s in both trees).

**Consequences.** No code change. The one genuinely open timing
deviation remains `PADDLE_VELOCITY` (2× too *fast*, tracked in
`docs/audits/2026-07-13-gameplay-logic-parity.md` finding #1). This ADR
records the auto-launch as confirmed-faithful so it is not re-opened as a
bug.

## ADR-072: `-debug` is now functional; the `=` skip-level cheat is restored

**Status:** Accepted (2026-07-16)

`ctx->debug_mode` was set from the parsed `-debug` CLI flag
(`src/game_init.c:322`) but never read anywhere — the flag was
inert. The original's debug-gated cheat key, `=` (`XK_equal`,
`original/main.c:511-522`), was never ported, so there was nothing
for the flag to gate.

**Original behavior.** `handleGameKeys` treats `XK_equal` as a cheat
key: when the global `debug` flag is set, it calls
`SkipToNextLevel` (`original/blocks.c:2409-2462`) and posts
`"Cheating, skip level ..."`; otherwise it posts
`"Stop trying to cheat!!"` and does nothing
(`original/main.c:511-522`). `SkipToNextLevel` walks the block grid
and, for every occupied block *except* the special/bonus/indestructible
types (`BONUSX2`, `TIMER`, `BONUSX4`, `BONUS`, `BLACK`, `BULLET`,
`MAXAMMO`, `BOMB`, `DEATH`, `REVERSE`, `HYPERSPACE`, `EXTRABALL`,
`MGUN`, `WALLOFF`, `MULTIBALL`, `STICKY`, `PAD_SHRINK`,
`PAD_EXPAND` — an exemption list that differs from
`StillActiveBlocks`'s (`original/blocks.c:2482-2541`) by exactly one
type: `ROAMER_BLK` sits in `StillActiveBlocks`'s exemption list but not
in this one, so the original itself kills roamers on cheat while never
counting them toward level completion — a single required-block
predicate can't reproduce both readings at once (ADR-074 covers the
ruling for this port), calls `DrawBlock(display, window, r, c, KILL_BLK)`
(`original/blocks.c:2450`). `DrawBlock`'s `KILL_BLK` case
(`original/blocks.c:1867-1871`) is not a silent removal: it calls
`PlaySoundForBlock(blockP->blockType)` immediately, then
`SetBlockUpForExplosion(row, col, frame)`, which arms the *same*
explosion lifecycle a ball or bullet hit would arm. Every tick,
`ExplodeBlocksPending` (`original/blocks.c:1480`) advances that
lifecycle, and on each block's final animation frame
(`original/blocks.c:1543-1548`) calls
`AddToScore((u_long)blockP->hitPoints)` followed by `DisplayScore`.
**The cheat therefore awards full score for every required block it
kills, plays each block's explosion sound at kill time, runs the
explosion animation, and — separately —
shakes the screen** (`SetSfxEndFrame(frame + 140);
changeSfxMode(SFX_SHAKE)`, `original/blocks.c:2460-2461`) once for
the whole sweep. Only after `ExplodeBlocksPending` finalizes the last
required block does `StillActiveBlocks` read false and the normal
level-complete path fire. Round 1 of this ADR claimed the cheat
"awards no score" — that was wrong; the score IS awarded, just
deferred to each block's finalize frame like any other kill.
Separately, `handleMiscKeys` treats `XK_plus`/`XK_KP_Add` as
volume-up and `XK_minus`/`XK_KP_Subtract` as volume-down
(`original/main.c:820-846`); `keys.c:195`'s help screen already
labels this pair `+`/`-`, unchanged by this ADR.

**The SDL scancode problem.** `XK_equal` and `XK_plus` are the same
physical key with and without Shift — X11's keysym layer resolves
them separately, but `SDL_Scancode` does not; `SDL_SCANCODE_EQUALS`
fires for both. The existing binding
`[SDL2I_VOLUME_UP] = {SDL_SCANCODE_EQUALS, SDL_SCANCODE_KP_PLUS}`
silently treated every unshifted `=` as volume-up, which is why the
cheat could not be ported as a second binding on the same scancode
without a shift check.

**Decision.** Add `SDL2I_DEBUG_SKIP` bound to
`SDL_SCANCODE_EQUALS` only; `SDL2I_VOLUME_UP` keeps
`SDL_SCANCODE_KP_PLUS` (numpad `+`, unambiguous, still fires
volume-up unshifted). `game_input_global` branches on
`sdl2_input_shift_held()`: Shift held routes to the existing
volume-up path (`sdl2_audio_volume_up` + `"Maximum volume: N%%"`,
matching `original/main.c:822`); unshifted, in `SDL2ST_GAME`, is the
cheat — gated on `ctx->debug_mode`, posting the same two original
messages verbatim.

The skip mechanism routes each occupied "required" block
(`RED_BLK`..`PURPLE_BLK`, `COUNTER_BLK`, `DROP_BLK` — precisely the
set `block_system_still_active`, `src/block_system.c:1165-1174`,
checks, itself a faithful port of `StillActiveBlocks`) through
`block_system_explode(ctx->block, row, col, frame)` — the *same*
explosion-arming call the ball-hit and gun-hit paths use
(`game_callbacks.c` default case in `on_block_hit`,
`gun_cb_on_block_hit`) — rather than the earlier round's
`block_system_clear`, which silently deleted the block with none of
`SkipToNextLevel`'s observable effects. `block_system_explode` only
arms the explosion; `block_system_update_explosions`, called once
per tick from `game_modes.c:331-332` exactly as it is for ordinary
kills, advances the animation and — on each block's last stage —
fires `game_callbacks_on_block_finalize`, which calls
`score_system_add(ctx->score, (unsigned long)hit_points, ...)`. This
reproduces `AddToScore` at the same deferred timing as
`ExplodeBlocksPending` (`original/blocks.c:1543-1548`): a level-1
playtest against 63 required blocks showed the score unchanged
immediately after the cheat fires, then up **8550 points** after 30
ticks of finalize processing, once every block's explosion completes
(verified with an ad hoc throwaway harness driving `game_create` +
`game_input_global` + `block_system_update_explosions` directly;
not part of the committed test suite).

`game_callbacks_on_block_finalize` does not play a sound (the
ball/gun-hit paths already played one at hit time via
`play_block_hit_sound`, before the finalize callback exists to fire
for them). Because the cheat bypasses those hit-time callsites, round
1 played each exploded block's sound inline in the cheat loop via
`block_sound_lookup` + `sdl2_audio_play_at_percent`, reproducing
`DrawBlock`'s `PlaySoundForBlock(blockP->blockType)`
(`original/blocks.c:1868`) at kill time rather than finalize time.

**Round 2 fix: single "touch" play instead of one play per block.**
A level-1 playtest showed the per-block approach exploding ~44
required blocks in a single tick. Every required block type — `RED`,
`BLUE`, `GREEN`, `TAN`, `YELLOW`, `PURPLE`, `COUNTER`, `DROP` — maps
to the same sound, `"touch"` (`src/block_sound.c:26`), so the loop
issued ~44 simultaneous requests to play the identical sample. SDL2's
`Mix_PlayChannel` has 16 mixer channels (`src/sdl2_audio.c:248`); once
they're all occupied, further requests fail and log `"WARN:
sdl2_audio: no free channel for 'touch'"` — a level-1 cheat produced
~28 of these warnings. The original's X11/Nas sound path had no such
channel ceiling, so this divergence is purely a modern-mixer artifact,
not a game-logic bug. Since all ~44 requests were for the *same*
sample, playing it once per sweep instead of once per block is
audibly indistinguishable — a human ear cannot separate 44
simultaneous copies of one 100ms sample from one copy, and the mixer
would silently drop most of them anyway. `game_input.c` now tracks
whether any block exploded (`bool cleared`) and, once the loop exits,
plays `"touch"` at volume 99 exactly once — `sdl2_audio_play_at_percent(ctx->audio,
"touch", 99)` — guarded on `ctx->audio`, before the screen shake is
armed. This is a modern-mixer adaptation, not a design change: score,
animation, and shake timing are all unchanged from round 1.

The screen shake is set once after the loop, guarded on `ctx->sfx`:
`sfx_system_set_mode(ctx->sfx, SFX_MODE_SHAKE)` +
`sfx_system_set_end_frame(ctx->sfx, frame + 140)`, matching
`SetSfxEndFrame(frame + 140); changeSfxMode(SFX_SHAKE)`
(`original/blocks.c:2460-2461`) — a single shake for the whole sweep,
not one per block.

No state transition is forced. `game_rules_check`
(`src/game_rules.c:463-483`) sees `still_active() == 0` only once
every required block's explosion has finalized, and takes the normal
completion path (bonus screen) on that later tick — exactly as an
ordinary level clear would.

**Consequences.** `-debug` now does something: without it, `=` in
`SDL2ST_GAME` only posts "Stop trying to cheat!!"; with it, `=`
explodes the level's required blocks — sound, animation, and a
screen shake — awards their combined `hit_points` as score once the
explosions finalize, and the game proceeds to the bonus screen a few
ticks later, same as beating the level legitimately (no bonus
multiplier is skipped or awarded specially — the existing
bonus-screen logic runs unmodified). Shift+`=` and numpad `+` both
remain volume-up; `-`/numpad `-` remain volume-down, untouched.

## ADR-073: Using the `=` skip-level cheat disqualifies the session from ALL high-score boards

**Status:** Accepted (2026-07-16)

ADR-072 restored the `=` debug skip-level cheat (`src/game_input.c`,
`ctx->debug_mode` gate): it explodes every required block on the
grid through the real explosion lifecycle, and
`game_callbacks_on_block_finalize` awards each block's `hit_points`
via `score_system_add` exactly as a legitimate kill would
(`original/blocks.c:1543-1548`). Nothing in ADR-072 stopped a
cheated score from reaching either high-score board — Cursor's
review of PR #194 flagged this: the cheat awards full score with
nothing gating the personal or global table insert.

**Original behavior.** `handleGameKeys` (`original/main.c:511-522`)
posts `"Cheating, skip level ..."` and calls `SkipToNextLevel`
unconditionally once `debug` is set — no flag records that the
session cheated, and `EndTheGame`/`ResetHighScore`
(`original/level.c:437-455`) apply no cheat check. A 1996 cheated
session could rank on the *local* high-score table (there was no
online/global table in 1996 to protect).

**Decision — deliberate deviation.** This port tracks cheat use with
a new per-session flag, `ctx->cheated`
(`include/game_context.h`), and gates high-score submission on it:

- `src/game_input.c`'s `=`-cheat branch sets `ctx->cheated = true`
  only on the path that actually explodes blocks
  (`ctx->debug_mode` true) — not merely because `-debug` was
  passed, and not on the `"Stop trying to cheat!!"` no-op path.
- `start_new_game` (`src/game_modes.c:99-196`) resets
  `ctx->cheated = false` at the top of every new game, so a cheat
  used in a prior session never carries forward. `start_new_game`
  and the play-test entry point in `mode_game_enter`
  (`src/game_modes.c:228-266`) are the only two paths that set
  `ctx->game_active = true`; play-test never reaches
  `submit_score` at all — `game_rules_ball_died` and
  `game_rules_check`'s level-complete transition to
  `SDL2ST_HIGHSCORE` are both gated `!ctx->play_test_active`
  (`src/game_rules.c:409,419,471`) — so only `start_new_game`'s
  reset matters for score-eligible sessions.
- `submit_score` (`src/game_modes.c:1015-1074`) is the *only*
  call site in `src/` for both `highscore_io_insert` (personal,
  line ~1034) and `highscore_io_insert_global_atomic` (global,
  atomic per-uid dedup, line ~1088) — confirmed by grep across
  `src/`. A single guard at the top of `submit_score`,
  `if (ctx->cheated) return 0;`, therefore blocks both boards in
  one place: no personal insert, no personal-file write, no
  global insert, no in-memory `hs_global` refresh. The return
  value (`0`) matches the existing "no global board / rejected"
  contract, so callers (`mode_highscore_enter`,
  `src/game_modes.c:1146,1206`) fall through to the same
  `PERSONAL`-table display and skip the `youagod` "boing master"
  sound exactly as they already do for a rejected global insert.

This mirrors the existing `ctx->savegame_restored_session` guard
(`src/game_modes.c:1062`, ADR-057-adjacent), which disqualifies a
loaded-save session from the *global* board only — a save file is
user-editable but a personal-table entry is already under that same
user's control, so it's still eligible. The cheat flag is stricter:
using `=` also disqualifies the *personal* table, because unlike a
save file, a cheated score was never actually earned by play in
this session at all.

**Consequences.** A cheated game still shows the score climbing on
the HUD in real time — live-play scoring (`score_system_add`) is
untouched; only the high-score *table* insert is blocked. The
player sees no new high-score-table entry, no "boing master"
prompt/sound, and the post-game display falls back to whichever
table was already showing. The `"Words of wisdom Boing Master?"`
dialogue prompt in `mode_highscore_enter`
(`src/game_modes.c:1189-1206`) is gated on
`highscore_io_would_be_global_master`,
`!ctx->savegame_restored_session`, and `!ctx->cheated` (round 2,
2026-07-16) — a cheated session that would otherwise rank #1
globally never sees the wisdom prompt at all, matching the
`!ctx->savegame_restored_session` term it sits alongside, so there's
no dialogue whose answer `submit_score` would then silently
discard.

## ADR-074: Explosion timer uses `>=`; the skip-level sweep moves into `block_system`

**Status:** Accepted (2026-07-16)

Two fixes land together because the second was blocked on the first:
the cheat's explosions never finalized until the timer comparison was
fixed, and fixing the timer exposed that the grid sweep didn't belong
in the caller that had it.

**Part 1 — the explosion-timer fix.** `block_system_update_explosions`
gated advancement on `bp->explode_next_frame != frame` (exact
equality), a direct port of `original/blocks.c:1502`. That comparison
is safe in the original because every explosion is armed and checked
inside the same single-threaded per-tick loop — arm-then-check always
sees a consistent `frame`. This port arms explosions from two call
sites at different points in the frame: ball/gun hits inside
`mode_game_update` (same tick the check below runs, so `==` still
works), and the `=` debug skip-level cheat from `game_input_global`,
which reads `frame` once per *visual* frame, before the per-tick
update loop runs. By the time `block_system_update_explosions`
executes, `frame` has already advanced past the value the cheat armed
with, so `==` never matches again — the block sits `exploding` forever,
`blocks_exploding` never drains, and `block_system_still_active` never
reads 0, so the level never reaches `SDL2ST_BONUS`. Changed the guard
to `frame < bp->explode_next_frame` (i.e. `>=` fires), matching the
due-or-past convention already used for the roamer/drop/random
movement timers (ADR-070) and the ball-system timers. Each call still
advances at most one stage (`explode_slide++`, `explode_next_frame +=
BLOCK_EXPLODE_DELAY`), so ball-hit explosions animate and score exactly
as before — this is strictly an armed-cheat unblock, not a change to
ordinary-kill timing.

**Part 2 — the grid sweep belongs in `block_system`, not its caller.**
The first cut of the cheat (`docs/specs/2026-07-16-debug-skip-cheat-
design.md`, mission m-2026-07-17-005 round 1) moved the ~80-line
grid-walk-and-explode body out of `game_input_global` and into
`game_rules_skip_level`, but kept the `MAX_ROW`x`MAX_COL` loop and the
per-cell `block_system_is_occupied`/`get_type`/`explode` calls there —
trading an input-layer grid leak for a rules-layer one. That is a
placement bug specific to *this* codebase's structure, not a fidelity
question: `block_system` is the only module with direct field access
to the grid (opaque-context pattern, ADR-016); every other module,
including `game_rules`, queries it through the public API. A second,
independent encoding of "which blocks are required" already existed in
`block_system_still_active`; a third copy of the same fact in
`game_rules.c` would be one more place for the two to drift apart.

**Decision — our structure, not a port of the original's.** We are
explicit that this is a structural choice, not a fidelity requirement:
the *behavior* (which blocks clear, full score per block, one "touch"
burst, the 140-frame shake, normal level completion once
`still_active()` reads 0) still matches `SkipToNextLevel`
(`original/blocks.c:2409-2462`) and its citations in ADR-072/073. The
*code layout* does not mirror the original at all — `SkipToNextLevel`
inlines its own grid walk and its own (slightly different, see below)
exemption switch, duplicating what `StillActiveBlocks` already encodes.
This port instead puts every fact in exactly one place:

- **`block_system_type_is_required(int block_type)`** (`src/
  block_system.c`) is the single predicate for "must this block be
  cleared for the level to complete". `block_system_still_active` and
  the new sweep below both call it; they cannot disagree.
- **`block_system_explode_all_required(block_system_t *ctx, int
  frame)`** (`src/block_system.c`, `include/block_system.h`) is the
  *only* grid iteration for "clear every required block". It walks the
  grid once, arms `block_system_explode` on every occupied cell whose
  type is required, and returns the count armed. It has no
  `game_ctx_t`, audio, sfx, or score dependency — it unit-tests against
  a bare `block_system_t` with nothing else stubbed.
- **`game_rules_skip_level(game_ctx_t *ctx, int frame)`** (`src/
  game_rules.c`) is a thin orchestrator with zero grid knowledge: it
  calls `block_system_explode_all_required`, plays one "touch" sound
  if the returned count is nonzero, arms the shake, sets
  `ctx->cheated`, and posts the message. No `MAX_ROW`/`MAX_COL`, no
  per-cell block queries.
- **`game_input_global`** (`src/game_input.c`) is dispatch only: it
  resolves the Shift-vs-unshifted `=` branch and the `ctx->debug_mode`
  gate, then calls `game_rules_skip_level`. It has no block-system
  include at all.

**The roamer decision, restated as our invariant.** `SkipToNextLevel`'s
own exemption list (`original/blocks.c:2427-2452`) and
`StillActiveBlocks`'s (`original/blocks.c:2506-2533`) differ by exactly
one type: `ROAMER_BLK` is exempt (non-required) in
`StillActiveBlocks` but not exempt in `SkipToNextLevel`, so the 1996
cheat kills roamers (400 pts) for a type the completion check never
waited on in the first place. A single predicate cannot encode both
readings. We rule that `block_system_type_is_required` must equal the
completion check it is also used to short-circuit — the cheat's
kill-set and the level-complete check are the same question asked
twice, and they must have the same answer, or the cheat could explode
a block that doesn't unblock the level, or leave one behind that
would. `ROAMER_BLK` stays non-required in this port's single predicate.
The forgone 400 roamer points are an artifact of the original's own
internal inconsistency between two functions that were never meant to
agree, and are unobservable to a player: the cheat is `-debug`-gated
and was never available in a normal 1996 session.

**Consequences.** `make check` (format, cppcheck, ctest debug, ctest
ASan+UBSan, deb-lint) passes unchanged; `test_keybindings` and the
existing block/rules/still-active unit tests pass with no behavior
change, because the sweep and the predicate are the same operations,
just relocated. Testability improves: the predicate, the sweep, and
the orchestration are each checkable at their own layer without
standing up the other two (`docs/specs/2026-07-16-debug-skip-cheat-
design.md` §Testability). Any future caller that needs "explode every
required block" (there is currently only one — the cheat) gets it from
`block_system_explode_all_required` rather than writing a fourth copy
of the grid walk.

## ADR-075: Private atomic writes for personal game files

**Status:** Accepted (2026-12-19)

The original writers open the destination directly (`original/file.c:274`,
`original/highscore.c:946`). A fixed temporary name can collide with a
second writer or follow a stale symlink. A permissive umask can expose
one player's data to other local accounts.

The config, save and personal score writers use `private_file_open`.
It creates missing directories with mode 0700 and leaves existing
directories alone. `openat` creates a unique file with mode 0600 next
to the destination using an exclusive create and a random name. Each
writer closes its file before renaming it in the pinned directory.
The player's chosen parent directories must be trusted. The file formats
stay unchanged.

The global leaderboard keeps its installed ownership and inode. Debian
provisions the lock and score files for the games group. Development
installs that need a new lock request mode 0660, subject to the umask.
Opening an existing lock preserves its permissions and inode.

## ADR-076: Shared release numbering and signed APT upgrades

**Status:** Accepted (2026-12-19)

The port's Debian package used version `2.4-2` before the project adopted
its own release numbering. Debian sorts that version above `1.0.13-1`.
APT would leave those players on the older game.

Resume the original game's numbering with 2.5.0 across all channels.
Debian adds its packaging revision (`2.5.0-1`). Both installed versions
upgrade without a Debian epoch. Validate the upstream version against
CMake and the release tag before publishing.

Publish one stable amd64 package through GitHub Pages. The repository
signs package indexes with a dedicated OpenPGP subkey. The deb822 source
embeds the public key so trust is limited to this repository. CI tests
upgrades from `2.4-2` and rejection of a modified index with an ephemeral
test key. Only the protected signing job receives the release signing key.

**Consequences.** `.github/workflows/apt.yml` requires the tag to be in
the history of `master` and checks the signed build provenance against
that commit. The package version comes from the tag so later changes on
`master` cannot change which file is signed. A failed release or unavailable
GitHub Pages deployment leaves users on the last published package.
`packaging/apt/publish.sh` embeds `packaging/apt/xboing.asc` in the source
file. Clients must refresh it when the signing key rotates. `packaging/apt/test.sh`
checks the upgrade and rejects tampering without using the production key.

## ADR-077: Reuse text textures and avoid blending opaque backgrounds

**Status:** Accepted (2026-12-19)

**Context.** ADR-006 chose a temporary texture for every text draw.
During level one, the title, timer and eight power-up labels each drew
two layers every frame. This required 20 text rasterizations and texture
uploads per frame, including frames where every label stayed the same.
The original draws shadow and foreground separately (`original/misc.c:122–185`).
The SDL port keeps both layers and their positions.

**Decision.** `src/sdl2_font.c` keeps 64 textures per font context in
insertion order. Each key owns the text and includes the font and RGBA
color. Positions are independent of the texture. Labels over 95 bytes or
16,384 pixels use the temporary path. `src/game_main.c` clears cached text
on device reset. The font context releases textures before renderer shutdown.

`src/sdl2_texture.c` checks the alpha of 32-bit images at load time.
For fully opaque images SDL can copy pixels without blending. During
gameplay and pause, `src/game_render.c` skips space tiles completely
covered by an opaque playfield. Partial tiles still draw at their original
coordinates. Transparent images retain their blend mode.

**Consequences.** At four bytes per pixel the cache retains at most 4 MiB
of pixel data plus driver overhead. Texture loading does extra work once.
The fixed timestep, input handling, frame limit and game rules are unchanged.
In two paired release-build trials on a private 1280×900 Xvfb display,
the game and ten independent CPU workers shared two logical CPUs. The
95th-percentile frame interval fell from 37 to 22 ms with SDL software
rendering and from 32–34 to 27 ms with Mesa OpenGL. These results measure
frame intervals in the test environment, not physical input latency.

## ADR-078: Build Linux packages on the oldest supported Ubuntu LTS

**Date:** 2026-12-19

**Implementation:** `CMakeLists.txt`, `tests/CMakeLists.txt`,
`packaging/apt/apt.dockerfile`, `packaging/apt/test-platforms.sh`,
`.github/workflows/test.yml` and `.github/workflows/release.yml`.

**Context.** Ubuntu 22.04 rejected the 2.5.1 package because it required
glibc 2.38 and SDL_mixer 2.6. The same source compiled with Ubuntu 22.04
headers uses older symbols. Its SDL companion packages supply pkg-config
metadata without CMake configuration files.

**Decision.** Support Ubuntu LTS releases during standard maintenance.
Build one amd64 package against the oldest supported release and verify
it on each supported LTS and Debian 13 before publication. Prefer SDL
CMake targets and fall back to pkg-config for missing companion targets.
Run the cursor, renderer and mode tests on a virtual X11 desktop when the
Linux SDL dummy driver lacks cursor and grab support.

For Apple Silicon, test and bottle each macOS release receiving Apple
security updates and Homebrew Tier 1 support. Pin the runners by version
so changes to GitHub's default image cannot silently raise the minimum.

**Consequences.** Review the matrices and image digests at each OS release
and retirement. When Ubuntu 22.04 leaves standard maintenance in May 2027,
move the build to 24.04 and repeat the installation checks. The native
developer build remains available independently of Docker.

## ADR-079: Move gameplay drawing inside the SDL window during explosions

**Date:** 2026-12-20

**Context.** `original/sfx.c:277-316` moves an X11 child window every
five ticks. SDL draws the playfield and status panels into one window.
Moving the desktop window would also move the score and controls.

**Decision.** `src/game_render.c` uses the position calculated by
`src/sfx_system.c` for the playfield background, clipping, border and
objects. The HUD, editor and attract screens keep their fixed origins.
The SDL renderer redraws each frame, so no X11 backing store is needed.
`src/game_callbacks.c` starts the 70-tick effect on bomb completion
(`original/blocks.c:1571`). The level skip keeps its 140-tick wave
(`original/blocks.c:2460`). Overlapping shakes keep the later deadline.

`original/blocks.c:1001-1054` marks a block with dynamite for a later
hit. The SDL game already clears the selected color immediately in
`src/game_rules.c`. To give that action visible feedback without changing
the rules or adding a sound, shake for 70 ticks only if it clears blocks.

**Consequences.** Pause preserves the offset. New games, level changes,
editor play-tests and restored saves discard transient effects. The same
frame drawing code supports pixel readback before presentation in
`tests/test_gameplay_pixels.c`.

## ADR-080: Pin development tools separately from distribution builds

**Date:** 2026-12-20

**Context.** CMake caches compiler and library paths. Mixing host, Nix
and Homebrew paths led to incompatible glibc and SDL libraries. GCC 16
also diagnosed bounded string copies that passed with the native compiler.

**Decision.** `flake.nix` and `flake.lock` define the development shell
and native CTest check for Linux x86-64, Linux ARM64 and Apple Silicon.
The Makefile owns the commands. The shell selects Ninja and separate
directories under `build/nix`. `pyproject.toml` and `uv.lock` pin the
optional Python comparison environment. `.github/workflows/nix.yml`
exercises the development setup alongside native CI.

**Consequences.** On Linux only the sanitizer test process needs an
explicit SDL3 library path for SDL2 compatibility. Coverage uses `-Og`
because the fortified libc headers require optimization. Compare coverage
with runs using the same compiler and flags. Keep Debian builds in their
native environment and Homebrew bottles on their target platforms (ADR-078).
Players need no Nix installation.

## ADR-081: Run SonarQube analysis with project-scoped credentials

**Date:** 2026-12-21

**Context.** The maintained game and archived X11 code have separate
SonarQube Cloud projects. CMake records absolute paths to the compiler
and headers, and only the maintained project has coverage reports.

**Decision.** `.github/workflows/sonar.yml` exchanges GitHub OIDC
credentials for a short-lived token per project and waits for both
quality gates. A job without OIDC access runs `scripts/changed-coverage.sh`
through the Makefile and `flake.nix`. The maintained scanner restores the
compiler and headers from the signed Nix cache using CMake's compilation
database. The archive uses the Linux compiler flags from its Makefile
and a command for every tracked C source, including alternate audio
backends. Header preparation runs without OIDC access. Both scans use
the same revision.

Both projects retain their own `previous_version` period with
`sonar.projectVersion` unset. A release tag must not move the review
boundary and drop unaddressed changes from the gate. See
[the release checks](CI.md#new-code-across-releases).

**Consequences.** No stored scan token is required. Each PR head must
include its base revision. Fork and Dependabot PRs retain the offline
scope check. A failed quality gate fails its scan job.

## ADR-082: Drive isolated XBoing sessions from recorded scenarios

**Date:** 2026-12-21

**Context.** The C replay harness controls individual simulation ticks.
Live X11 input and frame capture exercise the desktop executable but
depend on scheduling. A test must never send keys to a player's window.

**Decision.** `scripts/game_session.py` owns process lifetime, isolated
profiles, Xvfb and window access. `scripts/game_automation.py` owns
XBoing scenarios, generated inputs and versioned checkpoint records.
`tests/test_replay_gameplay.c` uses the existing replay engine and v2
save functions to prepare a moving ball. The ordinary game loads it
through `-load` (ADR-038). Exact visual comparisons continue to use the
original X11 captures described in `docs/TESTING.md`.

**Consequences.** The installed game has no automation commands or test
dependencies. Other games can reuse the display and process design without
depending on XBoing's save or replay format. Linux CI preserves logs and
screenshots. Desktop captures check visible transitions; reproducible
simulation checkpoints come from the test binary.

## ADR-083: Validate paths and single-line text before use

**Date:** 2026-12-21

**Context.** File names, level titles, player names and scores come from
environment settings and files. A shortened path can select the wrong
file. Control characters can change the meaning of terminal output.
The original level writer opens its destination directly
(`original/file.c:274`), which follows a symbolic link at the destination.

**Decision.** In `src/checked_input.h`, `checked_path_copy` rejects
control characters, malformed UTF-8 and parent components.
`checked_child_path` accepts only a single file name below its root.
`single_line_copy` drops control characters, including directional
overrides, and never splits a UTF-8 character when shortening a label.
`src/checked_fs.c` walks directory components by descriptor and checks
file names against the selected directory when listing is permitted.
Search-only directories allow XBoing's standard file names and numbered
levels from `src/game_files.h`. Custom names require directory listings.
Both paths check
the opened file's type and identity before I/O and
rejects symbolic links while elevated.
`src/private_file.c` uses the same directory descriptor for temporary
file creation, cleanup and replacement, even if the parent is renamed.
`src/highscore_io.c` locks the sidecar and updates the same open score file.
Only an empty file can be initialized without parsing a version. A
nonempty leaderboard with a parse error is preserved for administrator
recovery, superseding ADR-041's automatic replacement of corrupt data.
The editor uses the same private temporary file and atomic rename as
personal scores, saves and preferences (ADR-075) for personal levels.
An explicit `XBOING_LEVELS_DIR` retains the original shared-directory
contract. New shared levels respect the process umask. Existing regular
levels are updated in place after checking their identity, so ownership,
permissions and inode survive. Like the original writer, this in-place
update can leave a partial file if interrupted.

**Consequences.** Paths with spaces, non-ASCII names and `./` roots still
work. Use a direct path instead of a `..` component. Unprivileged reads
can follow links to regular files. Saving over a link replaces it and
leaves its target alone. Parent directories remain trusted. The level format and the
installed global leaderboard's ownership and locking contract are unchanged.
Unlike byte truncation in `original/file.c:149`, message labels reserve
room for the closing separator and stop before a partial UTF-8 character.
This affects display only. The stored title retains its original capacity.
