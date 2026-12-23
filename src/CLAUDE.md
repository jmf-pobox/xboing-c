# Source Code — Agent Instructions

@docs/BUILDING.md

Read the full build guide above before modifying source.

## Architecture

State machine game loop in `game_main.c`: 16 modes driven by
`sdl2_state_update()` with function pointer dispatch. Mode transitions
via `sdl2_state_transition()`.

### Key Modules

| Module | Role |
|--------|------|
| `game_main.c` | Event loop, drives `sdl2_loop_update` |
| `game_init.c` | Context creation, stub_tick/stub_render callbacks |
| `game_input.c` | Input dispatch: `game_input_global` (once/frame), `game_input_update` (per tick) |
| `game_modes.c` | Mode enter/update/exit handlers, pending flags |
| `game_render.c` | Render dispatch per mode |
| `game_render_ui.c` | Screen-specific renderers (intro, demo, keys, etc.) |
| `game_callbacks.c` | System callback wiring, `attract_cycle[]` table |
| `game_rules.c` | Per-frame rule checks, ball death, level completion |

### Compile Defines

The SDL2 build sets `XBOING_DATA_DIR` from CMake's installation prefix.
`src/paths.c` resolves XDG directories and `XBOING_LEVELS_DIR`.
Setgid launches ignore `XBOING_SCORE_FILE`. In 2.5.3 `-setup` reports
`XBOING_SOUND_DIR`, but playback looks up `sounds` through the installed
data directories. See `xboing.man.in` for the `XDG_DATA_DIRS` workaround.

## Code Conventions

- `.clang-format` at repo root: LLVM base, 4-space indent, 100 columns, Allman braces
- `snake_case` functions/variables, `UPPER_SNAKE_CASE` macros/constants
- Module-prefix public APIs: `ball_system_update()`, `sfx_system_get_enabled()`
- Library modules have a `.h` in `include/`. Entry points (`game_main.c`) may not. Include guards: `#ifndef MODULE_NAME_H`
- System includes first (alphabetized), blank line, project includes (alphabetized)
- Reformat only files you're already modifying (except dedicated formatting passes)
