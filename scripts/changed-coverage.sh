#!/usr/bin/env bash
# Run from the repository root with make changed-coverage in the Linux Nix shell.
set -euo pipefail
ref=$(git rev-parse --verify --end-of-options "${COVERAGE_BASE:-origin/master}^{commit}")
head=$(git rev-parse HEAD)
base=$(git merge-base "$ref" "$head")
out=build/nix/sonar
check_tree() {
    if [[ $(git rev-parse HEAD) != "$head" || -n $(git status --porcelain) ]]; then
        echo 'Changed-line coverage requires a clean checkout of the same commit throughout.' >&2
        exit 1
    fi
}
check_tree
mkdir -p "$out"
rm -f "$out"/changed.{md,json} "$out"/sonar-{c,python}.xml
find "$out" -name '*.gcda' -type f -delete
XBOING_TEST_BUILD="$out" make sonar-coverage COVERAGE_DIR="$out"
jq -e 'length > 0 and any(.[]; .file | endswith("/tools/capture_gameplay.c"))' "$out/compile_commands.json" >/dev/null
grep -q '<lineToCover ' "$out/sonar-c.xml"
grep -q '<line ' "$out/sonar-python.xml"
gcovr --root . --filter '^(src|include|tools)/' --lcov "$out/native.info" "$out"
grep -q '^SF:.*tools/capture_gameplay\.c$' "$out/native.info"
python3 -m coverage lcov --data-file="$out/.coverage" -o "$out/python.info"
check_tree
diff-cover "$out/native.info" "$out/python.info" --compare-branch "$base" \
    --ignore-staged --ignore-unstaged --total-percent-float --format "json:$out/diff-cover.json"
jq --arg base "$base" --arg head "$head" '
    . + {base: $base, head: $head} |
    if .total_num_lines == 0 then .total_percent_covered = null else . end
' "$out/diff-cover.json" > "$out/changed.json"
jq -r '"### Changed C and Python line coverage\n",
    (if .total_num_lines == 0 then "No executable lines changed in the measured files."
     else "\(.total_percent_covered)% covered; \(.total_num_violations) of \(.total_num_lines) lines missed." end),
    "\nCompared `\(.head)` with merge base `\(.base)`."
' "$out/changed.json" | tee "$out/changed.md"
