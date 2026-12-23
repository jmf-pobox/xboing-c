# Building XBoing

This document covers building, toolchain, quality gates, and packaging.
Read it in full before writing any code.

## Development with Nix

Install Nix with the `nix-command` and `flakes` experimental features
enabled. Work from the root of a Git checkout. `flake.lock` pins the
toolchain for x86-64 Linux, ARM64 Linux and Apple Silicon macOS. The first
run downloads tools into the Nix store. These commands also work without
direnv or an active development shell.

| Command | Purpose |
|---------|---------|
| `nix develop` | Open the shell and use the existing Makefile commands |
| `nix run .#build` | Configure and build with Ninja |
| `nix run .#play` | Build and launch the game with normal player settings; pass flags after `--` |
| `nix run .#test` | Build and run CTest |
| `nix run .#sanitize` | Build and run AddressSanitizer and UndefinedBehaviorSanitizer |
| `nix run .#quality` | Check formatting, static analysis, Markdown, audio and developer scripts |
| `nix run .#verify` | Run quality, test and sanitize |
| `nix run .#visual` | Compare gameplay with the original X11 references under Xvfb (Linux) |
| `nix run .#automation` | Run startup, gameplay, generated scenarios and exact pixel checks on Linux |
| `nix run .#stress` | Repeat the Linux gameplay scenario five times and compare checkpoints |
| `nix run .#replay -- build/automation/<run>/scenario.json` | Replay a recorded Linux scenario in a fresh directory |
| `nix run .#coverage` | Run instrumented tests and report coverage with gcovr (Linux) |
| `nix run .#changed-coverage -- origin/master` | Measure changed C and Python lines in a clean Linux checkout and write reports under `build/nix/sonar` |
| `nix flake check -L` | Build and run the native tests from the flake source in the Nix build environment |

The shell uses GCC 16 on Linux and requires Clang and compiler-rt 22.1.8
or newer on macOS. If you built
with Clang 21, remove `build/nix/debug` and `build/nix/asan` before
rebuilding so CMake picks up the new compiler and sanitizer runtime.
Pass `-- JOBS=2` to a build or test command to limit parallelism.
Debug, sanitizer and coverage builds use `build/nix/debug`, `build/nix/asan`
and `build/nix/coverage`. Native builds keep their own CMake caches.
After changing the toolchain pin, clear the affected Nix build directories
before reconfiguring. Stage new source files so the Git-backed flake sees them.

For automatic activation, copy `.envrc.example` to `.envrc` only if it
does not already exist. Otherwise merge its lines into your local file.
Review it before `direnv allow`. Keep secrets in ignored files. Run
`nix run .#build` once, then point clangd at `build/nix/debug/compile_commands.json`.
The shell exports `CLANGD_FLAGS` for editors that read it.

Nix supplies Python, PyYAML, coverage and uv. `make visual-check-setup`
installs the optional model comparison client from `uv.lock` in `.tmp/venv`.
The deterministic `visual` command needs no API key. To update pins, run
`nix flake update nixpkgs` or `nix develop -c uv lock --upgrade`, review
the corresponding lockfile and run `make nix-check`.

### Project commands in OpenCode

The checkout includes 15 commands in `.opencode/commands/`. Use
`/nix/build`, `/nix/test`, `/nix/quality`, `/nix/sanitize`, `/nix/verify`
and `/nix/diagnose` for development. `/xboing/run` opens the game.
Linux also supports `/nix/coverage`, `/nix/automation`, `/xboing/visual`
and the five [scenario commands](TESTING.md#linux-game-automation).
The formatter uses `clang-format` from `PATH`.

### Custom sound assets

In 2.5.3 `xboing -setup` reports `XBOING_SOUND_DIR`, but the audio
loader uses the installed asset search. Put the WAV files in
`$HOME/game-data/xboing/sounds/` and set the search path directly on the
game process after building. For a native build, use `./build/xboing` in
place of `./build/nix/debug/xboing`.

```bash
nix run .#build
XDG_DATA_DIRS="$HOME/game-data:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" ./build/nix/debug/xboing
```

The loader selects a whole directory. Include all sounds you want to play.
Set `XDG_DATA_DIRS` on the executable itself because the Nix development
environment can change the search path.

## Native build commands

Run these outside the Nix shell so CMake selects the host toolchain.

```bash
cmake --preset debug                          # Configure (build/, Debug)
cmake --build build                           # Build the game and all tests
ctest --test-dir build --output-on-failure    # Run unit + integration tests
./build/xboing                                # Run the game
```

### Sanitizer Build (ASan + UBSan)

```bash
cmake --preset asan                           # Configure (build-asan/)
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
```

### Debian Package

On Linux with SDL versions before 2.24, three window tests use a
virtual X11 display provided by Xvfb.

```bash
sudo apt install build-essential devscripts debhelper cmake pkg-config lintian apt-utils gnupg xvfb xauth \
    libsdl2-dev libsdl2-image-dev libsdl2-mixer-dev libsdl2-ttf-dev libcmocka-dev
dpkg-buildpackage -us -uc -b
sudo apt install "../$(bash packaging/apt/deb-name.sh)"  # installs /usr/games/xboing
```

For distribution, run `make lts-check` on amd64 with Docker Engine,
Buildx and access to the distribution repositories. It builds the release
package in `.tmp/lts/` and runs four clean install tests. The native build
in the parent directory can depend on newer system libraries.

### Dependencies (Source Build)

`libsdl2-dev`, `libsdl2-image-dev`, `libsdl2-mixer-dev`,
`libsdl2-ttf-dev`, `libcmocka-dev`, `pkg-config`. On Ubuntu 22.04, also
install `xvfb` and `xauth` for the window tests.

### CLion

The `debug` and `asan` CMake presets in `CMakePresets.json` are
pre-wired — open the project, pick a preset, build. Do **not** run
`cmake .` in the repo root (it pollutes the source tree).

### Legacy Build

The 1996 Xlib build (`original/Makefile`, `original/xboing`) is
preserved verbatim in `original/` for reference. It is not the active
build. The top-level `Makefile` is the modern wrapper around CMake.

## Makefile

**`make` is the source of truth.** Run `make help` to see every
target. Do not re-derive flag combinations from CI YAML — call the
wrapper.

Key targets:

| Target | Purpose |
|--------|---------|
| `make build` | Build the game and all tests (debug) |
| `make test` | Run the full ctest suite (debug build) |
| `make asan` | Configure + build the sanitizer preset |
| `make asan-test` | Run ctest under ASan + UBSan |
| `make run` | Build and run the game |
| `make check` | Run the native checks and the Nix checks on this host (see Quality Gates) |
| `make dev-check` | Run source quality, debug and sanitizer checks |
| `make native-check` | Run the native development and packaging checks without Nix |
| `make nix-check` | Evaluate the platform matrix, test the flake build, check the Python lock, run verification and run automation on Linux |
| `make sonar-scope` | Check scanner settings and archive command generation offline |
| `make sonar-archive` | Write `build/sonar/archive.json` for the Linux archive scan |
| `make formula-coverage` | Check the Homebrew formula and generate its coverage report using Homebrew Ruby |
| `make format` | Apply clang-format in-place |
| `make format-check` | Check formatting without modifying |
| `make cppcheck-src` | Static analysis on src/ |
| `make lint` | Markdown lint |
| `make deb` | Build a Debian package |
| `make deb-lint` | Build .deb + run lintian |
| `make lts-deb` | Build the release .deb in the pinned Ubuntu 22.04 container |
| `make lts-check` | Build once and test that package on Ubuntu 22.04, 24.04, 26.04 and Debian 13 |
| `make apt-test` | Test signed upgrades and reject tampered metadata using the built amd64 package |
| `make dogfood` | Install .deb, launch, verify window opens |
| `make golden-screen` | Capture original goldens (see docs/TESTING.md) |
| `make golden-all` | Capture all attract screen goldens |
| `make modern-screen` | Capture modern screenshots |
| `make visual-check` | LLM-based visual comparison |
| `make docs-pdf` | Rebuild the reports from the stored data with Python 3, jq, pdfLaTeX and BibTeX |
| `make study-check` | Reconstruct historical measurements in temporary Linux builds; see [study prerequisites](study/README.md) |
| `make study-github` | Compare the recorded merge and review data against GitHub with authenticated `gh` |

## Toolchain

| Tool | Purpose | Install |
|------|---------|---------|
| **gcc / clang** | Compilation with strict warnings | `apt install gcc clang` |
| **CMake** | Build system | `apt install cmake` |
| **clang-format** | Code formatting | `apt install clang-format` |
| **clang-tidy** | Deep semantic static analysis | `apt install clang-tidy` |
| **cppcheck** | Syntactic static analysis — **pinned to 2.22.0** to match CI. `lint.yml` builds that exact tag because the analyzer's style findings change between versions; a stale local cppcheck makes `make check` disagree with CI. | build the `2.22.0` tag from source (canonical). `apt` and `brew` track their own releases, so if you install from either, confirm `cppcheck --version` reports 2.22.0 before trusting `make check`. |
| **CMocka** | Unit test framework | `apt install libcmocka-dev` |
| **Valgrind** | Memory debugging | `apt install valgrind` |
| **shellcheck** | Shell script linting | `apt install shellcheck` |
| **markdownlint-cli2** | Markdown lint (`make lint`) | `npm install -g markdownlint-cli2@0.17.2` (falls back to `npx --yes markdownlint-cli2@0.17.2` if absent) — pinned to match `docs.yml`'s `markdownlint-cli2-action` v19.1.0; an existing global install takes precedence and is not repinned |
| **ImageMagick** | Screenshot capture (`import`) | `apt install imagemagick` |
| **xdotool** | X11 keystroke injection — native X11 sessions only (`XDG_SESSION_TYPE=x11`). Under XWayland, Mutter blocks focus transfer; xdotool delivers no keys to SDL2 windows. See `docs/TESTING.md` for the savegame-fixture + `-load` alternative that avoids key injection entirely. | `apt install xdotool` |
| **ydotool** (Wayland) | uinput-based keystroke injection — works regardless of compositor focus. Required only if you need to drive the modern SDL2 binary via keystrokes on a Wayland session. | `apt install ydotool` |

## Quality Gates

Run `make check` outside the Nix shell on a Debian-family development host
with Nix installed before every PR. It runs `make nix-check`, the scanner scope check, the
Homebrew formula check when available, the script path tests and these gates:

1. `format-check` — clang-format dry-run
2. `cppcheck` — static analysis on src/ and tests/
3. `lint` — markdownlint on all .md files
4. `audio-literals-check` — the `k_known_literals[]` list in tests
   matches the sound-name call sites in src/
5. `test` — ctest debug build (all unit + integration tests)
6. `asan-test` — ctest ASan + UBSan build
7. `deb-lint` — dpkg-buildpackage + lintian
8. `apt-test` — isolated signed repository and upgrade test on amd64
9. `lts-check` — amd64 package compatibility in Docker

On macOS use `make nix-check` and let CI cover `deb-lint`, `apt-test`
and `lts-check`. The Nix shell refuses `make deb` to prevent accidentally
shipping a binary linked to the Nix store. `make lts-deb` builds inside Docker.

Zero warnings, zero errors, all tests green. Never let CI catch
something you could have caught locally.

### Compiler Warnings Policy

Base warning set for all translation units:

```text
-Wall -Wextra -Wpedantic -Werror
-Wconversion -Wshadow -Wdouble-promotion
-Wformat=2 -Wformat-overflow=2
-Wnull-dereference -Wuninitialized
-Wstrict-prototypes -Wold-style-definition
```

For legacy files not yet modernized, suppress specific warnings
per-file in CMakeLists.txt rather than globally weakening the policy.
Track each suppression as a bead to resolve.

### Sanitizer Builds

| Sanitizer | What it catches | Flag |
|-----------|-----------------|------|
| AddressSanitizer (ASan) | Buffer overflows, use-after-free, double-free, stack overflow | `-fsanitize=address` |
| UndefinedBehaviorSanitizer (UBSan) | Integer overflow, null deref, alignment, shift errors | `-fsanitize=undefined` |
| MemorySanitizer (MSan) | Reads of uninitialized memory (clang only, Linux only) | `-fsanitize=memory` |

ASan + UBSan run in CI on every PR. MSan and Valgrind are periodic
deep checks. Sanitizers are not optional — they are the primary
safety net for a 30-year-old C codebase.

## CI Workflows

| Workflow | What it runs |
|----------|-------------|
| `lint.yml` | clang-format, cppcheck |
| `test.yml` | Matrix build: Debug + ASan, ctest |
| `nix.yml` | Pinned development environment on all three Nix platforms |
| `docs.yml` | markdownlint |
| `sonar.yml` | Scope checks, changed-line coverage and both hosted quality gates |
| `release.yml` | Debian and Homebrew publication, provenance and install checks |
| `apt.yml` | Signed APT publication and upgrade checks |
| `biff-notify.yml` | Notifications for selected failed push workflows |

See [the workflow map](CI.md#workflow-map) for triggers and
[the release guide](RELEASING.md) for updating the public tap.
