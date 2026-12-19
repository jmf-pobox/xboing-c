# Contributing to XBoing

Single entry point for getting a development environment running and
making a first change. It adds what's missing elsewhere (macOS setup,
a first-contribution walkthrough) and links out to the existing,
deeper docs rather than repeating them.

## Development Environment Setup

### macOS (Homebrew)

Not documented elsewhere in this repo — every existing build doc
assumes Debian/Ubuntu (`apt`). On macOS:

```bash
brew install cmake pkg-config sdl2 sdl2_image sdl2_mixer sdl2_ttf cmocka
cmake --preset debug
cmake --build build
ctest --test-dir build --output-on-failure
./build/xboing
```

The quality gates need three more tools:

```bash
brew install clang-format cppcheck node   # node provides npx for markdownlint
```

CI pins cppcheck to 2.22.0; confirm `cppcheck --version` matches or
static-analysis results can differ from CI (see
[docs/BUILDING.md](docs/BUILDING.md#toolchain)). The `deb-lint` gate
needs Debian packaging tools, so on macOS CI covers it.

### Linux (Debian/Ubuntu)

See the `apt install` step in [README.md's Building
section](README.md#building), or the full toolchain reference in
[docs/BUILDING.md](docs/BUILDING.md).

### IDE

CLion has pre-wired presets — see
[docs/development/CLION.md](docs/development/CLION.md).

## First Contribution Walkthrough

Not documented elsewhere. Confirms your setup works end to end before
you touch real code:

1. Build and run the test suite (commands above, or
   [docs/BUILDING.md](docs/BUILDING.md) if you're on Linux).
2. Run the game: `./build/xboing`. Clear a level to confirm SDL2
   rendering, audio, and input all work.
3. Make a trivial change — e.g. add a line to a test in `tests/` —
   and confirm `ctest --test-dir build --output-on-failure` reflects
   it after a rebuild.
4. On Linux, run `make check` and confirm all gates pass (format,
   cppcheck, markdownlint, audio-literals, ctest, ASan/UBSan ctest,
   deb-lint and signed APT upgrade on amd64). On macOS, run `make format-check cppcheck lint
   audio-literals-check test asan-test`; CI runs `deb-lint`. See
   [docs/BUILDING.md](docs/BUILDING.md#quality-gates) for what each
   gate checks.
5. Create a feature branch and open a PR following
   [docs/GIT.md](docs/GIT.md) — branch prefixes, commit message
   format, and the PR/review/merge process.

## Issue Tracking

This project tracks work with `bd` (beads), not GitHub Issues. Install
instructions: [github.com/steveyegge/beads](https://github.com/steveyegge/beads).
Workflow reference: [AGENTS.md](AGENTS.md).

## Where to Read Next

Recommended order after this doc:

1. [docs/BUILDING.md](docs/BUILDING.md) — toolchain, `make` targets, quality gates
2. [docs/TESTING.md](docs/TESTING.md) — the 5-layer testing strategy
3. [docs/GIT.md](docs/GIT.md) — branching, commits, PR workflow
4. [docs/WORKFLOW.md](docs/WORKFLOW.md) — full development lifecycle and Definition of Done
5. [CLAUDE.md](CLAUDE.md) — project principles and modernization rules (applies to human contributors too, not just AI agents)

Reference material, as needed:

- [docs/SPECIFICATION.md](docs/SPECIFICATION.md) — technical spec of the original game's 16 subsystems
- [docs/MODERNIZATION_CASE_STUDY.tex](docs/MODERNIZATION_CASE_STUDY.tex) — modernization case study: method, tooling, outcomes
- [docs/DESIGN.md](docs/DESIGN.md) — architecture decision records
