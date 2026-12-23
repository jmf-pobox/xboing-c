# XBoing

XBoing is a fast, colorful breakout arcade game. Bounce a proton ball
off your paddle to smash every block on the screen, then do it again
across 80 levels of bombs, teleports, sticky paddles, and power-ups.
Juggle up to five balls at once, chase the high score, and design your
own levels in the built-in editor.

A faithful SDL2 port of Justin C. Kibell's X11 original, XBoing 2.4
(released 1996). Current release: [**2.5.3**](https://github.com/jmf-pobox/xboing-c/releases/tag/v2.5.3).

Version 2.5.3 restores the red Killer ball, screen shake and impact effects.
It also protects scores, saves and preferences during file updates and
keeps level titles on one line without splitting UTF-8 characters.

Home page, screenshots, and downloads (including the original 1996 release): [techrescue.org/xboing](https://www.techrescue.org/xboing/).

![XBoing gameplay](screenshots/gameplay.gif)

## Install

XBoing installs with [Homebrew](https://brew.sh) on macOS and Linux:

```bash
brew install jmf-pobox/xboing/xboing
```

On Apple Silicon (macOS 15, 26 or 27) and Linux (x86_64 or aarch64), this pours a
prebuilt bottle — no compiler needed. Every other platform (e.g.
macOS Intel) falls back to Homebrew's normal source build
automatically.

**Debian 13 or Ubuntu 22.04, 24.04 or 26.04 LTS (amd64):**

```bash
curl -fsS https://jmf-pobox.github.io/xboing-c/xboing.sources -o xboing.sources
sudo install -m 644 xboing.sources /etc/apt/sources.list.d/
sudo apt update
sudo apt install xboing
```

Future updates arrive through `apt upgrade`. For a standalone install,
download the [amd64 Debian package](https://github.com/jmf-pobox/xboing-c/releases/download/v2.5.3/xboing_2.5.3-1_amd64.deb).
The [release page](https://github.com/jmf-pobox/xboing-c/releases/tag/v2.5.3)
also provides source archives and signed build provenance for the package.
To build from source, see [Building](#building).

## How to play

Run `xboing`. Clear every block on a level without letting the ball fall past your paddle.

- **Move the paddle** — move the mouse, or the arrow keys
- **Launch the ball** — `Space`, or click a mouse button
- **Fire bullets** — `K`, or click a mouse button
- **Pause / tilt / quit** — `p` / `t` / `q`

The full key map, the level editor, scoring, and every command-line option are in the manual:

```bash
man xboing
```

### Scores, saves and custom levels

Run `xboing -setup` to see file locations and `xboing -scores` to read
the active tables. Personal scores, new saves and preferences default to
`~/.local/share/xboing/`. The editor writes to `levels/` inside that
directory unless you set `XBOING_LEVELS_DIR` to a writable directory.

The Debian package also maintains a machine-wide table in `/var/games/xboing/`.
Homebrew uses personal scores by default. The attract screens show personal
entries when the shared table is empty. See the [manual source](xboing.man.in)
for file overrides, legacy saves and score recovery.

## History

Justin C. Kibell wrote the original XBoing on a SparcStation 2 to learn Xlib. Version 2.4 was released on 22 November 1996 and distributed via `ftp.x.org/contrib/games`. The game uses pure Xlib — no Motif, no Xt — with the XPM library for pixmap graphics, and was published under an X Consortium-style permissive license.

The 1996 sources are preserved verbatim in [`original/`](original/), including Kibell's [original README](original/README) and [copyright notice](original/COPYRIGHT).

![Block types](screenshots/block-legend.gif) ![Level editor](screenshots/level-editor.gif) ![Level preview](screenshots/level-preview.gif)

### Acknowledgements

- **Justin C. Kibell** — original game design, code, and artwork (1993–1997).
- **Arnaud Le Hors** — the XPM library that made Kibell's pixmap-driven graphics possible.
- **Anthony Thyssen** — background imagery.
- All the contributors who sent Kibell bug reports, patches, and platform fixes during the original game's lifetime. See [`original/README`](original/README) for the full credits.

## Modernization

This is an incremental modernization, not a rewrite. The 1996 Xlib sources stay in `original/` as the canonical reference; the new SDL2 implementation lives in `src/` and `include/`. Game behavior — level format, scoring values, physics constants, paddle bounce trigonometry — is preserved. All 80 original levels load and play unchanged.

| Subsystem | Original (1996) | Modernized |
|-----------|-----------------|------------|
| Windowing | Xlib + private colormap + GCs | SDL2 |
| Graphics | XPM via libXpm | PNG via SDL2_image |
| Audio | `fork()` + `/dev/dsp` + 12 platform drivers | SDL2_mixer |
| Sound format | `.au` (Sun audio) | WAV |
| Build | hand-written `Makefile` + Imake | CMake |
| Paths | compile-time `#define`s | XDG Base Directory spec |
| Fonts | XLFD bitmap fonts | bundled TTF via SDL2_ttf |

**Status**: All six phases of the [integration roadmap](docs/INTEGRATION_ROADMAP.md) are done. See the [current handoff](resume.md) and [Beads export](.beads/issues.jsonl) for remaining work.

For deeper detail:

- [Modernizing a 30-year-old system with AI (PDF)](docs/MODERNIZATION_CASE_STUDY.pdf) — how to test the old program, extract a pure C module, review an agent's changes and verify the installed result. Includes a runnable exercise. See the [LaTeX source](docs/MODERNIZATION_CASE_STUDY.tex) and [supporting research](docs/study/README.md). Build with `make docs-pdf`.
- [`docs/SPECIFICATION.md`](docs/SPECIFICATION.md) — full technical spec of the original game's 16 subsystems.
- [`docs/ARCHITECTURE_MODERN.tex`](docs/ARCHITECTURE_MODERN.tex) — from-to architectural changes and the modern codebase architecture.
- [`docs/INTEGRATION_ROADMAP.md`](docs/INTEGRATION_ROADMAP.md) — phase-by-phase port plan.
- [`docs/DESIGN.md`](docs/DESIGN.md) — architecture decision records.

## Building

Use [Nix](https://nixos.org/download/) with flakes enabled for development
on Linux (x86-64 or ARM64) and Apple Silicon macOS. Run from a Git checkout:

```bash
nix run .#build
nix run .#test
nix run .#play
nix run .#verify
```

`nix develop` opens a shell with the pinned tools. `nix run .#verify`
runs quality checks, debug tests and sanitizers. See [Building](docs/BUILDING.md)
for editor setup, Linux visual tests, coverage and native packaging.
On Linux, `nix run .#automation` exercises startup, gameplay, save restoration
and pixel comparisons on a private display. See [Testing](docs/TESTING.md#linux-game-automation).

### Native development build

Outside the Nix shell on Debian or Ubuntu:

```bash
sudo apt install build-essential cmake pkg-config xvfb xauth libsdl2-dev \
    libsdl2-image-dev libsdl2-mixer-dev libsdl2-ttf-dev libcmocka-dev
cmake --preset debug
cmake --build build
ctest --test-dir build --output-on-failure
./build/xboing
```

The presets need CMake 3.21 or newer; on older CMake, configure with `cmake -B build -DCMAKE_BUILD_TYPE=Debug` instead.

Sanitizer build — the primary safety net during modernization of a 1990s-era C codebase:

```bash
cmake --preset asan
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
```

The `Makefile` wraps these commands with `make build` and `make test`.
Run `make check` on a Debian-family host with Nix and, on amd64, Docker
and Buildx. See [quality gates](docs/BUILDING.md#quality-gates) and `make help`.

### Debian package

On Debian or Ubuntu, build and install a native `.deb`:

```bash
sudo apt install build-essential devscripts debhelper cmake pkg-config xvfb xauth \
    libsdl2-dev libsdl2-image-dev libsdl2-mixer-dev libsdl2-ttf-dev libcmocka-dev
dpkg-buildpackage -us -uc -b
sudo apt install "../$(bash packaging/apt/deb-name.sh)"
```

The package installs setgid `games`, which enables a shared, system-wide high-score table under `/var/games/xboing` (see [ADR-047](docs/DESIGN.md)) — something the Homebrew build does not provide.

### Source layout

| Directory | Contents |
|-----------|----------|
| `src/`, `include/` | SDL2 implementation: 40 static libraries and the game integration code |
| `.opencode/commands/` | Project commands under `/nix/` and `/xboing/` |
| `scripts/` | Automation, visual checks, coverage and release support |
| `tests/` | CMocka unit, integration, fuzz, and replay tests |
| `levels/` | 80 level data files, unchanged from 1996 |
| `sounds/`, `assets/` | Audio assets, fonts, and converted PNG sprites |
| `original/` | 1996 Xlib sources, preserved as reference |
| `docs/` | Specification, modernization plan, design decisions |
| `debian/`, `packaging/` | Debian packaging, `.desktop` file, AppStream metainfo, icons |

Read [`CLAUDE.md`](CLAUDE.md) for development principles, quality gates, and commit conventions; [`AGENTS.md`](AGENTS.md) covers the `bd` issue-tracking workflow.

## License

- **Modernization** (everything outside `original/`): [MIT](LICENSE), © 2025–2026 J Freeman (jmf-pobox).
- **Original 1993–1997 sources** (`original/`): X Consortium-style permissive license, © Justin C. Kibell. Preserved verbatim in [`original/COPYRIGHT`](original/COPYRIGHT).
