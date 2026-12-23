# Contributing to XBoing

Start in a Git checkout. Use the pinned development environment or the
native build instructions for your platform.

## Development Environment Setup

### Linux and Apple Silicon macOS (Nix)

Enable flakes and `nix-command`, then run:

```bash
nix run .#build
nix run .#test
nix run .#play
nix run .#verify
```

The flake supports Linux x86-64 and ARM64 and Apple Silicon macOS.
Use `nix develop` for an interactive shell and stage new files before
running flake checks. See [the build guide](docs/BUILDING.md#development-with-nix).

### Native macOS (Homebrew)

```bash
brew install cmake pkg-config sdl2-compat sdl2_image sdl2_mixer sdl2_ttf cmocka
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

Claim an issue and create a branch from `master` before editing files.

1. Build and run the test suite (commands above, or
   [docs/BUILDING.md](docs/BUILDING.md) if you're on Linux).
2. Run `nix run .#play` or the native `./build/xboing`. Clear a level to confirm SDL2
   rendering, audio, and input all work.
3. Make a trivial change — e.g. add a line to a test in `tests/` —
   and run `nix run .#test` or `make test` to rebuild and exercise it.
4. On a Debian-family host, run `make check` outside the Nix shell.
   The amd64 package checks require Docker and Buildx. On Apple Silicon
   run `make nix-check`; CI covers Debian packaging. See
   [docs/BUILDING.md](docs/BUILDING.md#quality-gates) for what each
   gate checks.
5. Push the branch and open a PR following
   [docs/GIT.md](docs/GIT.md) — branch prefixes, commit message
   format, and the PR/review/merge process.

## Issue Tracking

This project tracks work with `bd` (beads), not GitHub Issues. Install
instructions: [github.com/steveyegge/beads](https://github.com/steveyegge/beads).
Use `bd ready` for unblocked work and `bd show <id>` for details. After
changes, run `bd export -o .beads/issues.jsonl` and stage that file with
your change. Review the export before committing. See [AGENTS.md](AGENTS.md).

## Where to Read Next

Recommended order after this doc:

1. [docs/BUILDING.md](docs/BUILDING.md) — toolchain, `make` targets, quality gates
2. [docs/TESTING.md](docs/TESTING.md) — the 5-layer testing strategy
3. [docs/GIT.md](docs/GIT.md) — branching, commits, PR workflow
4. [docs/WORKFLOW.md](docs/WORKFLOW.md) — full development lifecycle and Definition of Done
5. [CLAUDE.md](CLAUDE.md) — project principles and modernization rules (applies to human contributors too, not just AI agents)

Reference material, as needed:

- [docs/SPECIFICATION.md](docs/SPECIFICATION.md) — technical spec of the original game's 16 subsystems
- [Modernizing a 30-year-old system with AI](docs/MODERNIZATION_CASE_STUDY.pdf) — test scaffolding, pure C extraction, agent assignments and release checks
- [docs/DESIGN.md](docs/DESIGN.md) — architecture decision records
