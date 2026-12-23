# Testing XBoing

This document covers the complete testing strategy. Read it in full
before writing any code or tests.

Testing a game is harder than testing a library. Most game code has
tight coupling to global state, hardware, and frame timing. The
strategy is to progressively decouple and test at every layer.

## Layer 1: Unit Tests (CMocka)

Pure logic with no side effects. Highest-value, lowest-cost testing.

### What to test

- Math utilities (collision geometry, trig paddle bounce, velocity clamping)
- State machines (game modes, ball states, block states, bonus sequence)
- Serialization (save/load round-trips, level file parsing, config parsing)
- Game rules (scoring, block point values, extra life thresholds, multipliers)
- String handling and text processing

### How to make legacy code testable

- Extract pure functions from modules that mix logic with I/O
- Introduce seams: pass function pointers instead of calling globals directly
- Replace `#include`-coupled singletons with struct pointers passed as parameters
- One test file per source file: `tests/test_<module>.c`

### How to run

```bash
ctest --test-dir build --output-on-failure        # all tests
ctest --test-dir build -R test_ball_system         # one test
```

## Layer 2: Integration Tests

Multiple subsystems working together, but still deterministic. Uses
`SDL_VIDEODRIVER=dummy` and `SDL_AUDIODRIVER=dummy` for headless
operation in CI.

### What to test

- Game loop ticking with fixed timestep (no real clock)
- Ball-block-paddle interaction lifecycle
- Level loading → block spawning → state verification
- Save → load → verify round-trip
- Keybindings: inject synthetic SDL events, verify state changes

### Keybinding test pattern

The keybinding tests (`tests/test_keybindings.c`) use this pattern:

1. Create game context via `game_create`
2. Transition to the target mode (INTRO, GAME, EDIT)
3. Inject a key via `inject_key(ctx, SDL_SCANCODE_X)` which calls
   `sdl2_input_begin_frame` + `sdl2_input_process_event`
4. Call the handler: `game_input_global(ctx)` for once-per-frame
   keys, `sdl2_state_update(ctx->state)` for per-tick keys
5. Assert observable state change

**Edge-triggered keys** (`just_pressed`) go in `game_input_global`
(called once per visual frame). **Held-key inputs** (paddle direction)
go in `game_input_update` (called per tick). Putting `just_pressed`
handlers in per-tick code causes multi-fire bugs.

### Fixtures

- `setup_attract` — game context in SDL2ST_INTRO
- `setup_game` — game context in SDL2ST_GAME with `use_keys=true`
- `setup_editor` — game context in SDL2ST_EDIT

### How to set up

- Use `SDL_VIDEODRIVER=dummy` (no rendering surface, fast)
- Headless — no display required
- Fixed random seed for reproducibility
- Tests registered via `xboing_add_integration_test()` in
  `tests/CMakeLists.txt`

### Command-line output checks

CTest registers `test_cli_output` when Python 3 is available and sets
`XBOING_TEST_BUILD` to the directory containing the built game. Nix
provides Python in the sandbox and development shell. This subprocess
suite checks `-setup` and `-scores` in a temporary profile, including
UTF-8 paths, JSON escapes, single-line output and invalid input.

### Savegame fixture pattern — seeding arbitrary game state

Save/load v2 (`docs/specs/2026-05-28-savegame-v2.md`, ADR-038) is
the load-bearing mechanism for reaching deep game state in tests.

**The problem it solves.** Without a fixture mechanism, a test that
needs to verify behavior at level 25 with KILLER active and a
half-damaged BLACK_BLK on the grid would have to either:

1. Replay 25 levels of synthetic input — slow, brittle, and
   re-runs every time the physics or scoring evolves.
2. Hand-construct the in-memory `game_ctx_t` by calling every
   subsystem's setter — verbose and silently goes stale when a
   subsystem grows new fields.

**The pattern.** The pure
`savegame_system_capture` / `savegame_system_restore` functions
(`include/savegame_system.h`) are the canonical way to seed deep
state.  A test writes a `savegame_data_t` + `savegame_level_t` in
memory, calls `savegame_system_restore(ctx, &info, &lvl)`, and the
context is now in that state — same as if the player had played
there, saved with `Z`, and later loaded with `X`.

```c
savegame_data_t info;
savegame_level_t lvl;
savegame_io_init(&info);
savegame_level_init(&lvl);
info.level = 25;
info.score = 125000;
info.lives_left = 2;
info.balls[0] = (savegame_ball_t){
    .active = 1, .state = BALL_ACTIVE,
    .x = 247, .y = 520, .dx = 3, .dy = -4,
};
info.specials.killer = 1;
lvl.cells[3][4] = (savegame_cell_t){
    .occupied = 1, .block_type = BLACK_BLK,
    .next_frame_offset = 20, /* mid-cooldown */
};
savegame_system_restore(ctx, &info, &lvl);
/* The ctx is now at level 25 with KILLER, a moving ball, and a
 * BLACK_BLK that will exit cooldown in 20 frames.  Tick from here. */
```

**Disk-backed variant.** When the test wants to exercise the JSON
I/O too (or share a fixture between tests):

1. Point `XDG_DATA_HOME` at a per-test tmp directory (the canonical
   redirection pattern preserves the caller's prior value — see
   `tests/test_savegame_system.c::setup`).
2. Use `paths_save_info` / `paths_save_level` to resolve the exact
   paths the load path will read from (under
   `$XDG_DATA_HOME/xboing/`).
3. Write the fixture data with `savegame_io_write` /
   `savegame_level_write` at those resolved paths.
4. Call `savegame_system_load(ctx)`.

`savegame_system_load` itself does not take a path — it always
reads from the standard XDG-resolved locations, so the redirect-
then-write pattern is what gives the test control.

**Why this matters for Layer 4.**  The visual fidelity pipeline
captures golden screenshots of specific game states.  Without the
fixture pattern, reaching "level 25 with active KILLER + 3
explosions in progress" requires scripting 25 levels of replay,
and every physics change re-breaks those replays.  With the fixture,
the test writes a JSON file with the desired state, loads it,
captures the screenshot — and the only failure mode the test cares
about is the rendering, not the path to get there.

**Caveat: it doesn't match the original 1996 behavior.** The
original loads `BALL_CREATE → BALL_READY` (ball reset to paddle,
waiting for space).  V2 resumes the ball mid-flight.  This is a
deliberate deviation, documented in ADR-038.  The fixture pattern
is the reason — without mid-flight resume, the loaded state isn't
actually "the saved state" and the fixture leverage evaporates.

## Layer 3: Replay / Golden Tests

Record inputs, replay deterministically, compare results.

### What to test

- Full game sequences (attract → gameplay → victory/defeat)
- Known bug reproduction
- Mode transition sequences (attract cycle order)

### Replay infrastructure

`tests/test_replay.c` provides:

- `replay_init(rctx, ctx, script)` — bind a script to a game context
- `replay_tick(rctx)` — one tick: `begin_frame` → inject scheduled
  events → `game_input_global` → `sdl2_state_update` → advance frame
- `replay_tick_until(rctx, target_frame)` — tick until frame N
- Scripts are arrays of `replay_event_t`:
  `{frame, action, pressed}` terminated by `REPLAY_END`

### How to run

```bash
ctest --test-dir build -R test_replay
ctest --test-dir build -R test_golden_attract
```

### Linux game automation

Run these commands at the checkout root. They use Nix and require no
desktop session. Each run gets a temporary home and save directory. The
live tests use their own Xvfb display, authentication cookie and dummy audio.

| Command | Checks |
|---|---|
| `nix run .#smoke` | Launch the game, capture startup, open the quit dialogue and exit through it. |
| `nix run .#gameplay` | Replay fixed ticks, save and reload a moving ball, then launch `xboing -load` and compare the pause message across two pauses and a resume. |
| `nix run .#properties` | Generate 16 combinations of seed and signed paddle movement with Hypothesis. Check direction, pause, score, paddle and ball restoration. |
| `nix run .#stress` | Repeat the live gameplay scenario five times and compare checkpoints with the first run. |
| `nix run .#replay -- build/automation/<run>/scenario.json` | Repeat a recorded case and compare the recorded checkpoints, if present. |
| `nix run .#automation` | Run smoke, gameplay, properties and the original gameplay pixel comparisons. |

`/nix/automation` runs the combined suite in OpenCode. Use `/xboing/smoke`,
`/xboing/gameplay`, `/xboing/properties`, `/xboing/stress` or `/xboing/replay`
for a single operation. The stress run is opt-in.

Each invocation prints a unique directory under `build/automation/`.
For downloaded traces, copy the run directory under `build/automation/`
before replay. The runner accepts only a regular `scenario.json` in a
direct child directory and rejects symlinked recordings.
Keep `scenario.json`, the logs and any PNGs together. A failure adds
`failure.json` and prints the replay command. A replay writes to a new
directory. Version 1 records the scenario, seed, signed number of movement
ticks and observed checkpoints. The C test binary owns the input sequence.
The seed also supplies a known score for the save test. Live window timing
is independent of the recorded simulation ticks.

The live startup flag, pause text and quit prompt have separate SDL
reference crops in `tests/golden/automation/` for the private 1280×1024
display. `make capture-window` uses the same `visual_capture.sh` PNG
capture as `make modern-screen`, targeting the runner's existing window.
The test allows up to 1% of pixels to differ by more than 8%
in grayscale intensity. It writes the difference mask beside the full
frame. Review these crops manually when changing the UI. They are
independent of the 33 exact original X11 gameplay comparisons.

## Layer 4: Visual Fidelity Tests

Screenshot capture + comparison for pixel-accuracy against the
original 1996 game. This is the layer that catches rendering bugs
invisible to unit and integration tests.

### When to use

Any change that affects rendering: new screens, visual polish,
sprite changes, font changes, layout adjustments, dialogue overlays.

### Golden reference capture

#### Gameplay: compare original X11 and SDL rendering

`ctest --test-dir build -R test_gameplay_pixels -V` runs ten cases,
including 33 exact RGB comparisons. It uses a software texture at logical
resolution, independent of window scaling. `make check` runs it with the
debug, sanitizer and Debian packaging suites.

For live X11 verification on Linux, run `make gameplay-pixels`. This
uses Xvfb and saves the SDL crops to `.tmp/visual-check/gameplay/`.
To regenerate the references, install `libxpm-dev`, `libx11-dev`,
`binutils`, `xvfb`, `xauth` and `imagemagick`, then run `make golden-gameplay`.
Review changes under `tests/golden/original/gameplay/` before committing.

The gameplay fixtures need precise events between screen transitions.
`scripts/capture_gameplay.sh` builds `HEAD:original` in a temporary
directory and renames its entry point. `make golden-gameplay` links
`tools/capture_gameplay.c` via CMake and runs it under Xvfb.
The driver runs the original update and draw routines on a mapped X11
window. `XGetImage` reads the play window synchronously at the indicated
ticks and ImageMagick converts the RGB data to PNG. Both renderers use
the same solid background to expose holes and leftover pixels.

`make golden-gameplay` owns the lossless PPM-to-PNG conversion for these
crops. `make modern-screen` and `make modern-bonus` use `import` to read
whole windows directly into PNGs. Neither accepts a PPM or captures the
original game between collision ticks. Verify regeneration with
`git diff --exit-code -- tests/golden/original/gameplay`.

| Reference | What the test compares |
|---|---|
| `slow`, `fast` | Speeds 1 and 9. Sample movement before and after sprite changes, Killer at tick 65 and normal movement again at 75 and 80 (`original/ball.c:390-422`). |
| `blocks` | Three frames across 26 types, including center strips and the 27-pixel timer explosion (`original/blocks.c:863-968,1480-1542`). |
| `paddle` | Contact awards 10 points and plays the paddle sound. The paddle stays visually unchanged (`original/ball.c:1090-1157`). |
| `tink` | A bullet exits the top at tick 237. Its 10×5 impact is centered at y=2, remains at 336 and disappears at 337 (`original/gun.c:173-215,256-265,521-531`). |
| `ball`, `bullet` | EyeDude walking and then absent. Both collision paths award 10,000 points, a message and one sound (`original/ball.c:1339-1347`, `original/gun.c:301-315`, `original/eyedude.c:360-391`). |

The shake cases compare complete SDL frames with a deterministic offset.
They verify the translated playfield, stationary HUD, disabled effects,
expiry and reset. The original X11 shake depends on server backing store
(`original/sfx.c:277-316`), so a static Xvfb capture cannot establish it.

#### Attract screens and bonus

Requires an X11 display (`DISPLAY` must be set). The capture scripts
use ImageMagick `import` which needs a live X server. Headless CI
uses the headless pixel comparison instead (see below).

Capture screenshots of the original binary as reference:

```bash
make golden-screen SCREEN=intro INTERVAL=200    # one screen
make golden-all INTERVAL=200                     # all attract screens
```

This runs `scripts/visual_capture.sh original` which:

1. Launches `original/xboing` with `-visual-capture <mode>`
2. Reads `XBOING_SNAPSHOT mode/substate/seq` signals from stdout
3. Captures the X11 window via ImageMagick `import`
4. Saves PNGs to `tests/golden/original/<mode>/`

Golden references are committed to the repo.

### Modern screenshot capture

```bash
make modern-screen SCREEN=intro INTERVAL=200
```

Saves to `.tmp/visual-check/modern/<mode>/`.

### How the capture pipeline works

`scripts/visual_capture.sh` launches the binary with
`-visual-capture <mode>`, reads `XBOING_SNAPSHOT mode/substate/seq`
lines from stdout via a FIFO, and captures the X11 window via
ImageMagick `import` on every signal. The script terminates on
`XBOING_SNAPSHOT_DONE` OR when the binary exits (FIFO EOF).

**Requires a mapped X11 window.** `import -window` can capture a window
on a desktop X server or on Xvfb. `SDL_VIDEODRIVER=offscreen` provides
no X11 window. Use `make modern-screen` for interactive capture or
`nix run .#automation` for the isolated Linux checks used in CI.

### Adding a new screen to the capture pipeline

Adding a new screen (e.g., bonus, gameover) requires changes in
**four** places. Missing any one of them causes silent failures.

1. **`src/game_init.c`** — add a name function and `vc_check` branch.
   For state machines whose content states (the ones the screen
   actually renders) live longer than one sub-frame, map each
   named state and leave wait/idle states as `NULL`:

   ```c
   static const char *vc_intro_name(int s)
   {
       switch (s) {
           case INTRO_STATE_TITLE:   return "title";
           case INTRO_STATE_BLOCKS:  return "blocks";
           case INTRO_STATE_TEXT:    return "text";
           case INTRO_STATE_EXPLODE: return "explode";
           default: return NULL;
       }
   }
   ```

   Add a pre-state snapshot for the mode's system in `stub_tick`,
   and a branch in `vc_check` that selects the right name function
   based on the SDL mode.

2. **`src/sdl2_cli.c`** — map the screen name to its `SDL2ST_*` mode
   value in the `-visual-capture` argument parser.

3. **`Makefile`** — add the screen to the `visual-check` target's
   screen list:

   ```makefile
   for screen in presents intro instruct demo keys keysedit \
                 preview highscore bonus; do ...
   ```

4. **Capture and commit the golden:**

   ```bash
   make golden-screen SCREEN=bonus INTERVAL=200
   git add tests/golden/original/bonus/
   ```

### State-transition gotchas

`mode_*_update` handlers call their system's `_update()` six
times per tick (`ATTRACT_FRAME_MULTIPLIER`) to compensate for the
modern fixed-timestep loop's slower tick rate. The `vc_check`
logic captures three patterns of state machine:

- **Persistent states (SPARKLE, intro EXPLODE, etc.).** State sits
  in one value for many ticks. Pre/post-transition detection fires
  the *pre* state's name on the tick the state changes; the
  persistent-state interval sampler then emits at the `INTERVAL`
  cadence while the new state is held. If your screen only
  produces `title-000.png` when more states exist, check that the
  persistent in-between states are named.
- **Multi-update cycling (e.g., `presents` credit stages).** State
  flashes through several values in a single tick. The relevant
  module exposes a separate accessor (e.g.,
  `presents_system_get_credits_stage`) that vc_check reads
  *after* the 6× loop to detect the latest "real" stage. See the
  PRESENTS branch in `vc_check` for the pattern.
- **Fast LIVE states with WAIT in between (bonus screen).** Each
  content state runs for exactly one sub-frame, then the state
  machine sets WAIT for `BONUS_LINE_DELAY=2400` sub-frames
  (≈ 3 s at default modern speed, matching the original's
  3-second pause between content lines). Pre/post sampling at
  render-frame granularity is hopeless — both samples land on
  WAIT and the LIVE state vanishes. **The fix is a monotonic
  `_get_highest_reached()` accessor on the system itself**,
  updated whenever a new content state is entered and queried by
  `vc_check`. See `bonus_system_get_highest_reached()` for the
  reference implementation. Renderers with `state >= X` content
  gating also benefit from this getter because raw enum values
  break when `WAIT > END_TEXT`.

### Build dependency gotcha

CMake's Makefile generator sometimes misses dependencies when you
change a `.c` file that's compiled into a static library —
`xboing` won't relink even though the underlying source changed.
Symptoms: code changes in `game_init.c` don't appear in
`./build/xboing`.

**Fix:** reconfigure to refresh dependency tracking:

```bash
cmake --preset debug
cmake --build build --target xboing
```

A `touch src/<file>.c` workaround works but may not invalidate the
linked static library. Reconfiguring is the safe path.

### Capturing original goldens

```bash
make golden-screen SCREEN=intro INTERVAL=200    # one screen
make golden-all INTERVAL=200                     # all attract screens
```

The original binary supports `-visual-capture <mode>` directly.
Goldens land in `tests/golden/original/<mode>/` and are committed.

### Capturing dialogue / pause overlays — and the xdotool trap

These screens require key injection. The right tool depends on
the display server, and getting it wrong wastes hours:

```bash
if [[ "$XDG_SESSION_TYPE" == "wayland" ]]; then
    # XWayland-hosted SDL2: Mutter blocks xdotool focus transfer.
    # Use ydotool (kernel uinput) or skip key injection entirely
    # via the savegame-fixture + -load pattern below.
    : # use ydotool, or autoload
else
    # Native X11: xdotool works against the legacy original/xboing.
    ./original/xboing &
    sleep 2
    xdotool search --name "XBoing" key q
    sleep 0.3
    import -window "$(xdotool search --name 'XBoing' | head -1)" \
        tests/golden/original/dialogue/quit-000.png
    pkill -f xboing
fi
```

The trap: `xdotool key --window <wid>` sends X11 events with
`send_event=True` which SDL2 filters out, and on Wayland the
plain `xdotool key` form doesn't help either because Mutter
won't transfer Wayland focus to an XWayland window via
`windowactivate`. Symptom: window found, xdotool exits 0,
binary stays on the title screen.

### Capturing in-game / bonus screens — the savegame fixture pattern

For screens that aren't reachable from the attract cycle
(`SDL2ST_GAME`, `SDL2ST_BONUS`, anything that needs prior
gameplay), the documented capture path is **savegame v2
fixture + `-load`**, not keystroke automation. This works
identically on native X11 and Wayland, has no focus games,
and exercises real production code paths.

Components:

1. **Fixture generator** (`tools/gen_bonus_fixtures.c`) — writes
   pairs of JSON files (`save-info.dat` + `save-level.dat`) per
   scenario. For bonus capture each fixture has an *empty*
   block grid: on load, `game_rules_check` sees no required
   blocks remaining and transitions to `SDL2ST_BONUS` on the
   first tick of `MODE_GAME`. Scenario stats (level, score,
   ammo, killer flag) come from `savegame_data_t`.
2. **Committed fixtures** at `tests/fixtures/bonus/scenario-N/`.
   Generated once via `make bonus-fixtures`, then committed.
3. **`-load` CLI flag** (`src/sdl2_cli.c`, consumed in
   `src/game_main.c`) — when set, the binary enters
   `SDL2ST_GAME` and immediately calls `savegame_system_load`.
   The state transition fires `mode_game_enter` first (which
   reloads the canonical level file), then the load replaces
   the grid with the fixture — mirroring the production X-key
   flow.
4. **Script glue** (`scripts/visual_capture.sh`) — when
   `VARIANT=modern` and `MODE=bonus*`, sets
   `XDG_DATA_HOME=$(pwd)/tests/fixtures/bonus/scenario-$N`
   so `savegame_system_load` reads from the fixture, and
   appends `-load` to the binary's argv. `BONUS_SCENARIO=N`
   env var selects which scenario.

Run end-to-end:

```bash
make bonus-fixtures               # one-time; regenerate if scenarios change
make modern-bonus-all             # captures all 4 scenarios × 8 substates
# (or `make modern-bonus SCENARIO=N` for a single scenario)
```

Output lands at
`.tmp/visual-check/modern/bonus-{1..4}/bonus/<substate>-000.png`.

### LLM judge comparison

```bash
make visual-check                               # compare all 8 screens
```

The Makefile target captures any missing modern screenshots first,
then runs `scripts/visual_check.py` which compares each modern
screenshot to its golden via Claude vision API and reports findings
in JSON.

Targeted single-screen comparison:

```bash
.tmp/venv/bin/python scripts/llm_compare.py \
    --original tests/golden/original/preview/level-000.png \
    --modern .tmp/visual-check/modern/preview/wait-002.png \
    --screen preview
```

Requires `ANTHROPIC_API_KEY`. Run `nix develop -c make visual-check-setup`
to install the optional dependencies pinned in `uv.lock`.

### User verification

Open both images side-by-side via two eog instances:

```bash
eog tests/golden/original/preview/level-000.png &
eog .tmp/visual-check/modern/preview/wait-002.png &
```

Each instance is a separate window — arrange them on screen for
direct comparison.

### Headless screen transition comparison

CTest runs `tests/test_attract_screenshots.c` with the dummy video
driver, software rendering and `-nosound`. It compares direct entry
with C-key navigation across six screens. Both paths start with the
same random seed so the preview selects the same level. More than 95%
of RGB pixels must match. The test also captures the quit dialogue.
Find the BMP files in `<build-dir>/tests/.tmp/`.

Keep `-nosound` in this fixture. It avoids an SDL_mixer teardown crash
observed with dummy audio in non-sanitized builds. The screenshot tests
exercise rendering only. Use `test_sdl2_audio` to check audio behavior.

Use the live X11 and ImageMagick pipeline above for fidelity checks:

- Polling state machines like `bonus_system` at
  `sdl2_state_update` granularity misses every LIVE substate
  inside the 6× per-tick sub-frame loop. The X11 capture
  pipeline avoids this because the binary itself emits
  `XBOING_SNAPSHOT` signals from inside the production update
  loop.
- Captures land as `.bmp`; the goldens are `.png`. Conversion
  layer adds another step that can drift.

Run the screen comparison under sanitizers:

```bash
ctest --test-dir build-asan -R '^test_attract_screenshots$' --output-on-failure
```

### Definition of Done gates 4-6

Visual fidelity tests map to the Definition of Done:

- **Gate 4 (visual verification):** Build, launch, navigate to the
  affected screen, capture screenshot, compare against golden
- **Gate 5 (LLM judge):** Run `make visual-check` or targeted
  `llm_compare.py`. New major findings must be fixed
- **Gate 6 (user verification):** Open in eog, user confirms

## Layer 5: Fuzz Testing

Feed malformed data to parsers and deserializers.

### What to fuzz

- Level file parsers
- Save file deserializers
- High-score JSON parsing
- Config file parsers
- Asset loaders

### Tools

libFuzzer (built into clang) or AFL++.

## Testing Priority

1. **Sanitizer builds first** — find memory bugs before any changes
2. **Serialization round-trips** — save/load is highest-risk for data loss
3. **Game rule unit tests** — capture current behavior before touching logic
4. **Input replay infrastructure** — enables regression testing
5. **Visual fidelity** — catches rendering bugs invisible to code tests
6. **Parser fuzz tests** — old C parsers are where security bugs live

## CI Coverage

The Linux 2.5.3 build registers 71 CTest tests. Check the current build
with `ctest --test-dir build/nix/debug -N` or `ctest --test-dir build -N`.
CTest includes `test_attract_screenshots` and bounded inputs for the four
parser fuzz harnesses. Long-running libFuzzer campaigns are manual.

| Layer | Runs in CI | Runs locally |
|-------|-----------|-------------|
| Unit tests | Yes (`test.yml`) | `make test` |
| Integration tests | Yes (`test.yml`) | `make test` |
| ASan + UBSan | Yes (`test.yml`) | `make asan-test` |
| Replay/golden | Yes (`test.yml`) | `make test` |
| Visual fidelity (LLM) | No | `make visual-check` |
| Headless screen transitions | Yes (CTest) | `make test` or `make asan-test` |
| Parser smoke inputs | Yes (CTest) | `ctest --test-dir build -R test_fuzz` |
| Continuous fuzz testing | No | Manual, Clang and libFuzzer |
| Live X11 gameplay and generated scenarios | Yes (`nix.yml`, both Linux CPUs) | `nix run .#automation` |
| Repeated gameplay checkpoints | No | `nix run .#stress` |
| Format check | Yes (`lint.yml`) | `make format-check` |
| cppcheck | Yes (`lint.yml`) | `make cppcheck` |
| Markdown lint | Yes (`docs.yml`) | `make lint` |
| Debian package and installed game | Yes (`test.yml`, `release.yml`) | `make deb-lint` and `make lts-check` |
| Signed APT upgrade | Yes (`apt.yml`) | `make apt-test` on amd64 |
| Homebrew install and bottles | Yes (`test.yml`, `release.yml`) | `make bottle` on a disposable Homebrew installation |
| SonarQube scope and coverage | Yes (`sonar.yml`) | `make sonar-scope` and `nix run .#changed-coverage -- origin/master` on Linux |
