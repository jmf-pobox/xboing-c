# CI Workflows — Agent Instructions

## Workflows

| File | Name | Triggers | Jobs |
|------|------|----------|------|
| `lint.yml` | Lint | Push to master, PRs | `clang-format` check, `cppcheck` on src/ and tests/ |
| `test.yml` | Build & Test | Push to master, PRs, nightly | Debug and sanitizer tests, Debian and Homebrew installs |
| `nix.yml` | Nix development | Push to master, PRs | `make nix-check` on Linux x86-64, Linux ARM64 and Apple Silicon macOS |
| `docs.yml` | Docs | Markdown changes on master or PRs | `markdownlint` on Markdown files |
| `biff-notify.yml` | Biff CI Notifications | Selected push workflows fail | Notify the project through Biff |
| `sonar.yml` | SonarQube | Push to master, PRs, manual | Offline scope check, Nix changed-line coverage and two OIDC-authenticated quality gates; see `docs/CI.md` |
| `apt.yml` | Publish APT | Successful Release, manual | Test upgrades, sign the APT index and deploy to GitHub Pages |
| `release.yml` | Release | `v*` tag push | Build .deb, publish Release, SLSA provenance, smoke-install, build + upload Homebrew bottles (`bottle`), emit tap-bump notes (`bottle-notes`) — see `docs/RELEASING.md` |

## Local Parity

Run `make check` on the Debian host before pushing. Hosted CI adds
cross-platform installs and authenticated SonarQube scans. Use
`make nix-check` on Apple Silicon; see `docs/BUILDING.md`.

## Rules

- Never weaken CI checks to make a PR pass. Fix the code.
- If a new tool or check is added to CI, add a corresponding `make` target.
- Matrix builds test both Debug and ASan presets — both must pass.
- Copilot review is requested per PR, not part of CI YAML. See `docs/GIT.md`.
- Cursor security review runs automatically on PRs (GitHub app, not workflow).
