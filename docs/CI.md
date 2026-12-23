# CI Standard Compliance

This document records how xboing-c satisfies `punt-kit/standards/ci.md`
and where each invariant is enforced. New contributors: read the standard
first. This file records **what and where**, not why — the standard has
the why.

## Workflow map

| File | Triggers | Purpose |
|------|----------|---------|
| `.github/workflows/lint.yml` | Push to master, PRs | `clang-format` + `cppcheck` static gates |
| `.github/workflows/test.yml` | Push to master, PRs, nightly | Build matrix + install-deb + install-brew matrix |
| `.github/workflows/nix.yml` | Push to master, PRs | `make nix-check` on x86-64 Linux, ARM64 Linux and Apple Silicon macOS |
| `.github/workflows/docs.yml` | `**/*.md` on master + PRs | markdownlint |
| `.github/workflows/release.yml` | `v*` tag push | Build .deb, publish Release, SLSA provenance, smoke-install both artifacts, build + upload Homebrew bottles, emit tap bump notes |
| `.github/workflows/sonar.yml` | Push to master, PRs, manual | Check scan scope and analyze maintained and archived code separately |
| `.github/workflows/apt.yml` | Successful Release, manual | Test, sign and publish the amd64 APT repository on GitHub Pages |
| `.github/workflows/biff-notify.yml` | Completion of Build & Test, Docs, Lint or Release | Notify Biff on failed push runs from this repository |

## Signed APT publication

The [2.5.3 release](https://github.com/jmf-pobox/xboing-c/actions/runs/51373508058)
and [signed deployment](https://github.com/jmf-pobox/xboing-c/actions/runs/51376523121)
completed on 23 December 2026. Ubuntu 22.04 verified the embedded key,
selected `2.5.3-1`, downloaded the same bytes as GitHub and launched the
game. An Ubuntu 24.04 upgrade from `2.5.2-1` retained the score contents,
ownership and permissions. The public package SHA-256 was
`0074dca5e8285d4c659ff2b429625bc2a4dd4c02fe437ea37d09b605dc23c6d5`.

### Upgrade from the original Debian package

The [2.5.0 release](https://github.com/jmf-pobox/xboing-c/actions/runs/50528558928)
triggered [APT publication](https://github.com/jmf-pobox/xboing-c/actions/runs/50529928898).
On Ubuntu 24.04 amd64, APT authenticated the public index with the embedded
key. Using the installed package database and isolated source and cache
directories, `apt-get -s install xboing` selected `2.5.0-1` over `2.4-2`
with no other package changes. The downloaded `.deb` matched the artifact
verified by `slsa-verifier` against tag `v2.5.0` byte for byte.

`make apt-test` uses a temporary signing key and a test database containing
only XBoing 2.4-2. It checks candidate selection, compares the downloaded
package with the local build and verifies that APT rejects a modified index. See
[Releasing XBoing](RELEASING.md#signed-apt-repository) for the live checks.

## Game automation

The Linux Nix jobs run `nix run .#automation` through `make nix-check` on
x86-64 and ARM64. Download the `gameplay-<runner>` artifact within 14 days
for screenshots, logs, scenario records and gameplay crops. See
[Linux game automation](TESTING.md#linux-game-automation) for replay commands.

## SonarQube security ratings

The [post-release scan](https://github.com/jmf-pobox/xboing-c/actions/runs/51380150009)
of `36691ab` passed both gates. The maintained project reported zero open
issues, zero security hotspots and A ratings for security, reliability and
maintainability. Coverage was 88.0% overall and 84.8% on new code. These
measurements apply to the SDL2 project. The separate archive preserves
historical findings and has no release target for retired operating systems.

`make sonar-scope` checks both configurations offline, including on fork
PRs. The maintained project covers source outside `original/` and skips
binary images, sounds, fonts and compiled PDF reports.
The archive project covers only `original/`. Each matrix job copies its
own settings to `sonar-project.properties` in a fresh checkout.

The maintained scan targets Python 3.12, 3.13 and 3.14. SonarPython
classifies Python files under `tests/` as tests. Ruby tests are classified
the same way. `make formula-coverage` uses Homebrew's Ruby
runtime to check the formula dependencies and measure the lines executed
when loading it. `make check` runs it whenever `brew` is on the path.
The macOS job sends the formula report to the maintained scan. The Linux
coverage job sends CMake's compilation database and the C and Python reports.
The scanner checks the revision and restores the compiler and headers
from the signed Nix cache without running the project build. C tests and fuzz
harnesses remain in the source analysis. The original scan receives no
coverage reports.

### Archive analysis and scanner warnings

`make sonar-archive` writes `build/sonar/archive.json` on Linux. It reads
the compile recipe with `make -Bn` and lists every tracked C file under
`original/`, including the standalone tests and alternate audio drivers.
The coverage job supplies X11, Xpm, CMocka, NAS and RPlay headers. The
scanner checks the command list against Git before requesting a token.
Compare the number of fully analyzed files and the statement parsing
statistics in the archive log. A fully analyzed file can have parse errors.

Linux lacks historical SDKs such as IRIX audio, Sun multimedia and BSD
`sys/sblast.h`. The alternate drivers stay in scope. Their quoted project
headers are separate from system headers, particularly SGI `<audio.h>`.
Missing SDKs and incompatible declarations limit how much Sonar can parse.

The scanner warns when the organization lacks the optional
[cryptography inventory](https://docs.sonarsource.com/sonarqube-cloud/advanced-security/cryptographic-posture).
SonarQube Cloud controls this feature. The Ruby analyzer also reports
duplication data for `tests/test_formula.rb`. The scanner discards that
data because duplication is measured on production sources. Keep the
file classified as a test and retain the formula coverage import.

Both scans check out the PR head and require it to include the target
revision. Run `make sonar-base COVERAGE_BASE=origin/master` to check this
locally. If it fails, merge the target branch into the PR branch.
Both scans wait up to 600 seconds for their quality gate. A failed gate
fails the job. Only scan jobs receive `id-token: write`.

### New code across releases

Both `master` branches use SonarQube's `previous_version` definition.
Leave `sonar.projectVersion` unset in both jobs. The analysis history for
both projects records `not provided` across the 2.5.2 release. Publishing
a tag therefore keeps outstanding changes in the same review period.
The archive follows its own history, independent of SDL releases.
Pull requests compare with their target branch.

When checking a release, compare the `VERSION` events in
`api/project_analyses/search` with the period date in
`api/qualitygates/project_status` for each project. Investigate any date
change before adopting a new baseline. Never use a build number or commit
as a project version.

The APT build uses `apt.dockerfile` and its matching
`apt.dockerfile.dockerignore`. Sonar treats `Dockerfile.*` as build
instructions, including a file named `Dockerfile.dockerignore`.

Run `nix run .#changed-coverage -- origin/master` from a clean Linux
checkout. The default base is `origin/master`. CI uses the PR base, the
previous push revision or `HEAD^` for manual runs. The Linux coverage job
publishes `changed.md` in the job summary and saves `changed.json`, both
XML reports and `compile_commands.json` in the `sonar-coverage` artifact.
Run `make sonar-revision` to compare the report with `HEAD`. The scanner
performs the same check inline to avoid running the PR Makefile with OIDC access.
When no executable C or Python lines changed, the percentage is `null`.

To activate [CI analysis for both projects](https://docs.sonarsource.com/sonarqube-cloud/analyzing-source-code/monorepo-support):

1. In the US region, keep `jmf-pobox_xboing-c` and add
   `jmf-pobox_xboing-c-original` under `jmf-pobox`. Bind both to
   `jmf-pobox/xboing-c` as a monorepo. Use `master` for both.
2. Enable secretless analysis for GitHub Actions in the SonarQube Cloud
   organization. Each job exchanges its GitHub OpenID Connect (OIDC)
   identity for a short-lived token scoped to its project. Fork and
   Dependabot PRs run only the offline check.
3. Once the workflow is on `master`, turn off automatic analysis for both
   projects. Set the Actions variable `SONAR_SPLIT_ENABLED` to `true`.
4. Run **Actions → SonarQube → Run workflow** on `master`. Verify both
   dashboards show that commit. Check that `src/config_io.c` appears only
   in the maintained project and `original/audio/LINUXaudio.c` only in
   the archive. Earlier ratings include both trees.

To roll back, disable the variable, let running scans finish and restore
automatic analysis for the maintained project after undoing the monorepo
binding.

## §1 — Per-OS floor

- **`.deb`** — `make lts-check` builds on Ubuntu 22.04 and installs the
  same amd64 package on Ubuntu 22.04, 24.04, 26.04 and Debian 13. Both
  `install-deb` and the release build run it before publication. `smoke-deb`
  checks the published download on Ubuntu.
- **Homebrew** — `install-brew` builds a local archive of the checked-out
  commit. `smoke-brew` uses the release tag. Both cover Apple Silicon
  macOS 15, 26 and 27 plus Linux x86-64. The release also bottles Linux ARM64.

Debug tests cover all three macOS versions and Ubuntu. The required
`macos-latest` check names select `macos-26` explicitly. GitHub calls
the macOS 27 runner `xcode-27`. Sanitizer tests run on Ubuntu.

## §2–§3 — CI runs what ships, verify through the installed artifact

`install-deb` and `install-brew` check the installed game:

1. Produce the packaging artifact the exact way a release would.
2. Install it with the exact command a user would.
3. Launch the installed binary and verify (a) the version string matches
   the packaged version and (b) headless smoke launch exits at the
   timeout, not on its own (see below).

The smoke-launch predicate refuses exit code 0 on purpose. xboing exits
0 when `game_create` fails (SDL init, missing assets), so accepting 0
would let a broken install pass a check meant to prove init works. The
only accepted exit codes are:

- `124` on Linux — GNU timeout without `--preserve-status`
- `142` on macOS — perl `alarm` delivers SIGALRM (14), shell exit 128+14

## §8 — Branch protection required-status-checks

The master ruleset (id 13438261) requires:

- `build (ubuntu-latest, debug, build)`
- `build (ubuntu-latest, asan, build-asan)`
- `build (macos-latest, debug, build)`
- `build (macos-15, debug, build)`
- `build (xcode-27, debug, build)`
- `install-deb`
- `install-brew (macos-latest)`
- `install-brew (macos-15)`
- `install-brew (xcode-27)`
- `install-brew (ubuntu-latest)`
- `clang-format`
- `cppcheck`

Update this list AND the ruleset in lockstep whenever a new leg is added
or a matrix expansion changes an existing name.

`markdownlint` is not required — `docs.yml` is path-conditional, so
requiring it would block any PR that doesn't touch `.md`.
`Cursor Automation: Find vulnerabilities` runs on PRs as a review but is
not a required status check — it does not fire on every PR, so requiring
it would wedge any PR it skips.

## §10 — Gate seen failing

> A new gate is not trusted until it has been observed failing.

### Rehearsal record: `release.yml` debmeta upstream gate

The `debmeta` step in `release.yml` (added in commit `af5b6a1`) compares
`debian/changelog` upstream against the tag. It was observed failing
2026-08-30 by pushing scratch tag `v0.99.99` against ci/release-yml-
determinism HEAD (`a3cb2f7`) with `debian/changelog` still at `1.0.11`.

- Workflow run: <https://github.com/jmf-pobox/xboing-c/actions/runs/33342662966>
- Failure output: `debian/changelog upstream (1.0.11) != tag (0.99.99)`
- Job exit code: 1 at the intended gate
- Cleanup: tag deleted from origin same session; no Release created (workflow
  aborted at build stage before publish)

### Rehearsal record: Linuxbrew bootstrap `pipefail` gate

The `install-brew` (test.yml) and `smoke-brew` (release.yml) steps
bootstrap Linuxbrew via `curl -fsSL <pinned> | NONINTERACTIVE=1 /bin/bash`
under `set -o pipefail`. The pipeline shape replaced
`bash -c "$(curl …)"`, which silently exits 0 when curl fails and
produces an empty script (Copilot finding on PR #213).

Rehearsed 2026-09-05 on both platforms CI ships to:

| Host | Platform | Sad path (bogus SHA) | Happy path (`bash -n`, pinned SHA) |
|------|----------|----------------------|-------------------------------------|
| pembroke | Ubuntu 24.04.4 LTS (kernel 6.17), curl 8.x | rc=22 (HTTP error) | rc=0 |
| keble | macOS 26.6 ARM64 (Darwin 25.6), curl (HTTP/2) | rc=56 (peer close on 404) | rc=0 |

Both platforms propagate curl's non-zero exit through `pipefail` and
fail the pipeline before bash executes. The pinned SHA
(`7a133dcc74051ee4efc79467ed215dfedf45aea2`) fetches over TLS and
parses as valid bash. macOS reports curl 56 rather than 22 because
its curl HTTP/2 backend surfaces the 404 as a peer close — the exit code
is different, but the propagation is identical, so the guard is
platform-independent.

The macOS host runs the rehearsal even though `install-brew (macos-latest)`
in CI skips the changed step (`if: runner.os == 'Linux'` — brew is
pre-installed on the runner). The rehearsal covers `smoke-brew` in
`release.yml`, which uses the same pipeline shape, and the release
workflow only fires on `v*` tag push — the CI check on this PR
could not have exercised it.

### Other gates in `release.yml`

- **Strict-semver validation** (meta step) — implicit rehearsal: pushing
  any tag not matching `^v[0-9]+\.[0-9]+\.[0-9]+$` fails during validation. Not
  formally rehearsed; the regex is simple enough that inspection suffices.
- **Formula rewrite post-condition** (smoke-brew) — grep check that the
  awk rewrite produced a `url` line. Untested; would require an
  indent-drift in `packaging/homebrew/xboing.rb` to observe.
- **SLSA provenance** (`provenance` job) — verified on
  [v2.5.3](https://github.com/jmf-pobox/xboing-c/releases/tag/v2.5.3).
  `slsa-verifier` 2.7.1 verified the published Debian package against
  its signed `.intoto.jsonl` attestation, source repository and tag.
  The verified source commit was `a3936ad836d5165f237cacfb83a18d13f9fa6283`. The
  earlier [v1.0.13](https://github.com/jmf-pobox/xboing-c/releases/tag/v1.0.13)
  verification identified `272f3256c87c7dd8b1a41d4c954e67cfa7017a72`. The
  job only runs on a `v*` tag push, and the generator's upload step is
  gated on `inputs.upload-assets && startsWith(github.ref, 'refs/tags/')`,
  so there is no dry-run path — rehearsing it end-to-end would mean
  publishing a throwaway GitHub Release to attach a real attestation to.
  The caller's three
  permissions (`actions: read`, `id-token: write`, `contents: write`)
  were confirmed to be exactly the union required by the reusable
  workflow's inner jobs. A commit-SHA pin on the `uses:` line was tried
  first and is affirmatively wrong — it was replaced with the `@v2.1.0`
  tag reference required by the generator (see §9's documented
  exception); a SHA pin here builds successfully but silently produces
  no attestation, so this is not a cosmetic preference, it is the
  difference between the job working and appearing to work. On each
  release, confirm a `.intoto.jsonl` asset
  attaches to the Release alongside the `.deb`, and that the sha256
  subject inside the attestation matches the sha256 of the shipped
  `.deb`. **Ordering caveat** (Copilot + Cursor, PR #215): `publish`
  creates and publishes the GitHub Release *before* `provenance` runs.
  The order is forced — the generator's `upload-assets: true` step
  needs the Release to already exist to attach the `.intoto.jsonl` to.
  So a failed `provenance` job leaves a public Release carrying the
  `.deb` with no attestation. This is tolerable for now because it
  fails differently than the SHA-pin bug above: that one failed
  *silently* — workflow green, no attestation, nobody notices, which is
  how it survived from PR #209 — while this ordering gap fails
  *loudly*: the workflow goes red and a maintainer sees it. A loud
  failure plus the next-release check above is an acceptable interim
  posture. Tracked as `xboing-gqhx`: draft the Release, attach the
  attestation, then publish.

- **`bottle` / `bottle-notes` jobs** (Homebrew bottling, bead xboing-157) —
  [2.5.3](https://github.com/jmf-pobox/xboing-c/actions/runs/51373508058)
  installed and launched five bottles on Apple Silicon macOS 15, 26 and 27
  and Linux x86-64 and ARM64. All five hashes matched the
  [published tap](https://github.com/jmf-pobox/homebrew-xboing/commit/0984a8e).
  A clean Linux x86-64 install from the tap reported `poured_from_bottle: true`
  and passed the architecture, version and headless launch checks.
  The earlier [release run 50515149293](https://github.com/jmf-pobox/xboing-c/actions/runs/50515149293)
  built, installed and launched the macOS Tahoe ARM64, Linux ARM64 and
  Linux x86-64 bottles. Each downloaded archive matched the SHA-256 in
  its JSON metadata and the generated formula block. The public tap
  upgraded 1.0.12 to 1.0.13 on Linux x86-64. The receipt confirmed
  `poured_from_bottle: true` and the headless launch reached the timeout.

Add a rehearsal record here whenever a new gate ships in a release-time
workflow.

## §9 — Security hardening

Actions and fetched scripts pinned by commit SHA, never floating
tags — §9 applies to anything the runner executes, not just `uses:`
steps:

- `actions/checkout@3d3c42e5aac5ba805825da76410c181273ba90b1` (v7.0.1, SonarQube and Biff)
- `actions/upload-artifact@cf430e030ddbb5b0abf93d22962f4752f3646cd9` (v7.0.2, SonarQube)
- `actions/download-artifact@9000827ccba6bdab643e8b6fd33ac0654aef8333` (v8.0.2, SonarQube)
- `actions/checkout@11bd71901bbe5b1630ceea73d27597364c9af683` (v4.2.2)
- `actions/upload-artifact@ea165f8d65b6e75b540449e92b4886f43607fa02` (v4.6.2)
- `actions/download-artifact@d3f86a106a0bac45b974a628896c90dbdf5c8093` (v4.3.0)
- `DavidAnson/markdownlint-cli2-action@05f32210e84442804257b2a6f20b273450ec8265` (v19.1.0)
- `Homebrew/install@7a133dcc74051ee4efc79467ed215dfedf45aea2` (2026-09-04) — Linuxbrew bootstrap installer, fetched via `raw.githubusercontent.com` in test.yml + release.yml

**Deliberate exception:** `slsa-framework/slsa-github-generator/.github/workflows/generator_generic_slsa3.yml@v2.1.0`
in `release.yml`'s `provenance` job is referenced by **tag**, not commit
SHA. This is the one action in the repo exempted from the SHA-pinning
rule above, and the exemption is intentional, not an oversight — do
not "fix" it back to a SHA pin.

The generator's own README requires it, in bold: reusable
builder/generator workflows "MUST be referenced by tag" so
`slsa-verifier` can verify the ref. `builder-fetch.sh` in that repo
enforces this mechanically — it rejects any ref that isn't
`refs/tags/vX.Y.Z` (exit 2 for a non-tag ref, exit 7 for a
non-semver tag). SHA-pinning this `uses:` line does not fail loudly;
the job runs to completion and simply produces no `.intoto.jsonl`,
which is the exact silent-loss-of-provenance failure this job exists
to prevent (see §10).

The compensating control: `builder-fetch.sh` downloads the builder
binary the tag points to and verifies *that binary's* SLSA provenance
with `slsa-verifier`, cross-checking the tag's resolved commit against
the provenance material. Integrity here comes from the verifier, not
from the ref being immutable — a tag can move, in principle, so this
is not equivalent to a SHA pin, only the generator's documented
substitute for one.

The release build checks the exact workflow commit GitHub recorded in
`referenced_workflows` for that run. A missing entry or mismatched SHA
stops the build before publication. When upgrading the generator, review
the commit, then update the tag and expected SHA together. The build job
needs `actions: read` to fetch that record.

Workflows default to `contents: read`. Individual
jobs escalate only what they need (e.g. `publish` gets `contents: write`;
`provenance` gets `id-token: write` for Sigstore OIDC).

The Linuxbrew bootstrap URL is pinned to a commit SHA in both
`test.yml` and `release.yml`. Bump when Homebrew updates the installer
— check quarterly, or when a release notes changes to the install
script.
