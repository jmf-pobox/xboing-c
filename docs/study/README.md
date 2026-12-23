# Reproducing the XBoing modernization study

The [field guide](../MODERNIZATION_CASE_STUDY.pdf) walks through the
engineering work. The [measurement supplement](methods.tex) compares three
committed trees and documents the tracker and review counts. It uses the
same LaTeX packages and generated tables. Build it separately from the
repository root:

```bash
make docs-gen
mkdir -p build/study
(
  cd docs
  pdflatex -halt-on-error -output-directory=../build/study study/methods.tex
  pdflatex -halt-on-error -output-directory=../build/study study/methods.tex
)
```

Open `build/study/methods.pdf` for the historical measurements.
The original [September measurements](../metrics.json) remain available
for comparison. Their version field tracks the game release independently.

| Last included PR | Git revision | Purpose |
|---|---|---|
| [64](https://github.com/jmf-pobox/xboing-c/pull/64) | `a5d5de0` | Proxy for the February component milestone, before integration |
| [228](https://github.com/jmf-pobox/xboing-c/pull/228) | `659c717` | Original study cutoff, September 26 |
| [288](https://github.com/jmf-pobox/xboing-c/pull/288) | `5b39392` | December 23, after the 2.5.3 release and verification |

## Build and check

Run from the repository root. `make docs-gen` renders [comparison.tex](comparison.tex)
from [measurements.json](measurements.json) using Python 3. It also runs
the existing jq-based metric and ADR generators. `make docs-pdf` runs
those steps and compiles the reports. Neither requires GitHub access.

To audit the data, use a full Git checkout on Linux with the
[native test dependencies](../BUILDING.md#dependencies-source-build),
Python 3.11 or newer, Git, tar and cloc. The reference run used CMake and
CTest 3.28.3, GCC 13.3 and cloc 2.12. Use a trusted checkout: CMake runs
the configuration logic from each pinned tree. No game or historical
test binary needs to run. To obtain the same cloc from the pinned flake:

```bash
cloc_path=$(nix build --no-link --print-out-paths --impure --expr \
  '(builtins.getFlake (toString ./.)).inputs.nixpkgs.legacyPackages.x86_64-linux.cloc')
PATH="$cloc_path/bin:$PATH" make study-check
```

`make study-check` exports each revision into a temporary directory,
configures a fresh Debug build and compares the reconstructed JSON and
LaTeX with the committed versions. It uses [merges.tsv](merges.tsv)
offline. `make study-github` separately checks that extract using
authenticated `gh` and GitHub GraphQL. Both commands print a diff and
fail on disagreement. The offline unit tests run with:

```bash
python3 -B -m unittest discover -s tests -p test_study_metrics.py
```

## Measurement rules

- Count distinct Git author dates (`%as`) and all commits reachable from
  each revision. PR membership requires a GitHub merge commit in that set.
  `subject_matches` reproduces the earlier `(#number)` search. The 59
  follow-up commits each match exactly one merged PR. Month counts use
  author dates. Directory counts compare each commit with its first parent
  and count each selected prefix at most once per merge.
- The TSV records only PR number, merge ID and three binary indicators.
  A `1` means the named GitHub account submitted a review by merge time.
  The accounts are `copilot-pull-request-reviewer`, `cursor` and
  `qodo-code-review`. The query pages through merged PRs into `master`.
  Larger review lists get a separate paginated query. The check rejects
  incomplete lists for included PRs. Deleted accounts,
  issue comments and local reviews cannot establish a match. A `0` says
  nothing about review quality or human participation. Review intervals
  are disjoint; overall PR counts are cumulative.
- Count C code lines in `src/` and `tests/` and C/C++ header lines in
  `include/` with `cloc --json --skip-uniqueness`. Exclude comments and
  blank lines. Count CMocka registration lines matching
  `^\s*cmocka_unit_test\w*\(` in `tests/*.c`. Read CTest's JSON inventory
  and subtract entries marked `DISABLED` to count enabled tests. Build
  dependencies and platform affect registration. No pass rate is inferred.
- Count decision headings and `.yml` workflow files. Join Beads exports
  by ID; retain tombstones in the status histogram. Count mission IDs by
  status and leave a missing ledger null. Commit markers count messages
  containing a matching line, case-insensitively. They do not measure cost,
  execution time or authorship share.

## Extending the series

The [collector](../../scripts/study_metrics.py) pins full commit IDs.
For a later study, keep the existing inputs, choose a new endpoint and
review the interval definitions, labels and one-merge-per-commit assumption.
Recheck the GitHub extract and the Linux configuration before accepting
new data. A changed count deserves investigation before publication.
Use the report's evidence index for measurements drawn from earlier
experiments, release jobs and issue records. The collector does not
repeat the performance trials, recover private sessions or query live
quality grades.
