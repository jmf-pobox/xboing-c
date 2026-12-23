# XBoing handoff — 23 December 2026

[XBoing 2.5.3](https://github.com/jmf-pobox/xboing-c/releases/tag/v2.5.3)
is published. The release tag points to `a3936ad`. The verification record
merged in [PR #287](https://github.com/jmf-pobox/xboing-c/pull/287).

## What shipped

- The signed APT repository distributes `2.5.3-1` for amd64. One package
  passed installation on Ubuntu 22.04, 24.04, 26.04 and Debian 13.
- The [Homebrew tap](https://github.com/jmf-pobox/homebrew-xboing/commit/0984a8e)
  provides Apple Silicon bottles for macOS 15, 26 and 27 and Linux bottles
  for x86-64 and ARM64. The public tap installation was verified on Linux x86-64.
- [CI evidence](docs/CI.md) covers provenance, upgrades and both quality
  gates. The maintained SDL2 project had zero open findings at `36691ab`.
  Preserve `original/` for reference. Retired platform support is outside
  the maintained release scope.

## Resuming development

Run `bd ready` for unblocked work, `bd blocked` for dependencies and
`bd list --all --limit 0` for the full history. The committed
[Beads export](.beads/issues.jsonl) records the last project update.
The release needs no additional publication steps.

Known issues include the sound directory reported by `-setup` differing
from playback (`xboing-c-oyr`), keyboard sanitizer timeouts under load
(`xboing-c-3xp`) and intermittent X11 capture failures (`xboing-c-tz6`).
Shared automation with Sorcery is deferred pending a separate decision
(`xboing-c-d21`).

Use [Building](docs/BUILDING.md) for Nix and native commands,
[Testing](docs/TESTING.md#linux-game-automation) for replay and visual checks,
and [Releasing](docs/RELEASING.md) for a future version. The previous
[editor handoff](docs/history/2026-07-12-editor-handoff.md) is archived.
