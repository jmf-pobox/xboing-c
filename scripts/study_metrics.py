"""Reconstruct the three case-study snapshots without changing the checkout."""

import csv
from collections import Counter
import io
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

DATA = Path(__file__).resolve().parents[1] / "docs/study"
REVISIONS = {
    "february": "a5d5de07f3df6103442e794f4181934ee67f02f6",
    "september": "659c717856700e6c2745790bd8d063719601b029",
    "december": "5b3939297b9ccd44cf40ae8184d1951efaf4fa85",
}
ACCOUNTS = ("copilot-pull-request-reviewer", "cursor", "qodo-code-review")
FIELDS = ("number", "commit", "copilot", "cursor", "qodo")
QUERY = """query($endCursor:String) {
  repository(owner:"jmf-pobox", name:"xboing-c") {
    pullRequests(first:25, after:$endCursor, states:MERGED, baseRefName:"master") {
      pageInfo { hasNextPage endCursor }
      nodes { number mergedAt mergeCommit { oid }
        reviews(first:100) { totalCount nodes { author { login } submittedAt } }
      }
    }
  }
}"""


REVIEW_QUERY = """query($number:Int!, $endCursor:String) {
  repository(owner:"jmf-pobox", name:"xboing-c") {
    pullRequest(number:$number) {
      reviews(first:100, after:$endCursor) {
        pageInfo { hasNextPage endCursor }
        nodes { author { login } submittedAt }
      }
    }
  }
}"""


def run(*args):
    return subprocess.check_output(args, text=True)


def review_pages(number):
    pages = json.loads(
        run(
            "gh",
            "api",
            "graphql",
            "--paginate",
            "--slurp",
            "-f",
            "query=" + REVIEW_QUERY,
            "-F",
            f"number={number}",
        )
    )
    return [
        review
        for page in pages
        for review in page["data"]["repository"]["pullRequest"]["reviews"]["nodes"]
    ]


def reviewers(pr):
    reviews = pr["reviews"]
    nodes = reviews["nodes"]
    if len(nodes) < reviews["totalCount"]:
        # The outer cursor pages PRs. Each long review list needs its own cursor.
        nodes = review_pages(pr["number"])
    if len(nodes) != reviews["totalCount"]:
        raise ValueError(f"Incomplete reviews for PR {pr['number']}")
    authors = {
        (review["author"] or {}).get("login")
        for review in nodes
        if review["submittedAt"] and review["submittedAt"] <= pr["mergedAt"]
    }
    return [int(account in authors) for account in ACCOUNTS]


def github_table(pages, commits):
    rows = []
    for page in pages:
        for pr in page["data"]["repository"]["pullRequests"]["nodes"]:
            oid = (pr["mergeCommit"] or {}).get("oid")
            if oid in commits:
                rows.append([pr["number"], oid, *reviewers(pr)])
    output = io.StringIO()
    writer = csv.writer(output, delimiter="\t", lineterminator="\n")
    writer.writerow(FIELDS)
    writer.writerows(sorted(rows))
    return output.getvalue()


def read_merges(text):
    result = {}
    numbers = set()
    reader = csv.DictReader(io.StringIO(text), delimiter="\t")
    if reader.fieldnames != list(FIELDS):
        raise ValueError("Unexpected merge columns")
    for row in reader:
        oid = row["commit"]
        number = int(row["number"])
        if oid in result or number in numbers or not re.fullmatch("[0-9a-f]{40}", oid):
            raise ValueError("Invalid or repeated merge")
        if any(row[key] not in ("0", "1") for key in FIELDS[2:]):
            raise ValueError("Review indicators must be binary")
        numbers.add(number)
        result[oid] = {key: int(row[key]) for key in FIELDS if key != "commit"}
    return result


def records(path):
    rows = [json.loads(line) for line in path.read_text().splitlines()]
    status = {row["id"]: row["status"] for row in rows}
    if len(rows) != len(status):
        raise ValueError(f"Repeated ID in {path}")
    return status


def measure(tree, rev, log, tests, cloc, merges):
    dates = set()
    commits = set()
    subjects = 0
    for line in log.splitlines():
        oid, day, subject = line.split(" ", 2)
        dates.add(day)
        commits.add(oid)
        subjects += bool(re.search(r"\(#[0-9]+\)", subject))
    issues = records(tree / ".beads/issues.jsonl")
    ledger = tree / ".punt-labs/ethos/missions.jsonl"
    missions = records(ledger) if ledger.exists() else None
    cases = sum(
        len(re.findall(r"^\s*cmocka_unit_test\w*\(", f.read_text(), re.M))
        for f in (tree / "tests").glob("*.c")
    )
    disabled = [
        t["name"]
        for t in tests
        if any(prop["name"] == "DISABLED" and prop["value"] for prop in t["properties"])
    ]
    stats = {
        "revision": rev,
        "commits": len(commits),
        "days": len(dates),
        "merged": len(commits & merges.keys()),
        "subject_matches": subjects,
        "adrs": len(
            re.findall(r"^#+ ADR-\d+:", (tree / "docs/DESIGN.md").read_text(), re.M)
        ),
        "workflows": len(list((tree / ".github/workflows").glob("*.yml"))),
        "cmocka": cases,
        "registered": len(tests),
        "enabled": len(tests) - len(disabled),
        "disabled": sorted(disabled),
        "beads": dict(Counter(issues.values())),
        "missions": dict(Counter(missions.values())) if missions is not None else None,
        "src_c": cloc["src"]["C"]["code"],
        "test_c": cloc["tests"]["C"]["code"],
        "public_headers": cloc["include"]["C/C++ Header"]["code"],
    }
    return stats, issues, {t["name"] for t in tests}, commits


def snapshot(rev, merges):
    log = run("git", "log", "--format=%H %as %s", rev)
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        tree = root / "src-tree"
        tree.mkdir()
        archive = root / "snapshot.tar"
        run("git", "archive", "--output", archive, rev)
        run("tar", "-xf", archive, "-C", tree)
        build = root / "build"
        run("cmake", "-S", tree, "-B", build, "-DCMAKE_BUILD_TYPE=Debug")
        tests = json.loads(run("ctest", "--test-dir", build, "--show-only=json-v1"))[
            "tests"
        ]
        counts = {
            name: json.loads(run("cloc", "--json", "--skip-uniqueness", tree / name))
            for name in ("src", "include", "tests")
        }
        return measure(tree, rev, log, tests, counts, merges)


def collect(merges):
    results = {name: snapshot(rev, merges) for name, rev in REVISIONS.items()}
    data = {name: result[0] for name, result in results.items()}
    _, old, before, base = results["september"]
    _, new, after, end = results["december"]
    if (
        not merges.keys() <= end
        or not base <= end
        or not results["february"][3] <= base
    ):
        raise ValueError("Inconsistent commit history or merge data")
    data["issue_transitions"] = dict(
        Counter(
            f"{old.get(i, 'absent')} -> {new.get(i, 'absent')}"
            for i in old.keys() | new.keys()
        )
    )
    data["added_tests"] = sorted(after - before)
    data["removed_tests"] = sorted(before - after)
    interval = end - base
    if not interval <= merges.keys():
        raise ValueError("Expected one recorded merge per follow-up commit")
    data["review_overlap"] = dict(
        Counter(
            "+".join(k for k in FIELDS[2:] if merges[oid][k]) or "none"
            for oid in interval
        )
    )
    previous = set()
    for name, (stats, _, _, commits) in results.items():
        group = [merges[oid] for oid in (commits - previous) & merges.keys()]
        stats["interval_reviews"] = {
            k: sum(row[k] for row in group) for k in FIELDS[2:]
        }
        stats["interval_reviews"]["none"] = sum(
            not any(row[k] for k in FIELDS[2:]) for row in group
        )
        previous = commits
    paths = Counter()
    months = Counter()
    markers = Counter()
    for oid in sorted(interval):
        day, body = run("git", "show", "-s", "--format=%as%n%B", oid).split("\n", 1)
        months[day[:7]] += 1
        for key in ("Mission:", "Delegation:", "Co-authored-by: Claude"):
            markers[key] += int(bool(re.search("^" + key, body, re.M | re.I)))
        files = run("git", "diff", "--name-only", oid + "^", oid).splitlines()
        paths.update(
            prefix
            for prefix in (
                "src/",
                "include/",
                "tests/",
                "docs/",
                ".beads/",
                ".github/workflows/",
                "packaging/",
                "original/",
            )
            if any(f.startswith(prefix) for f in files)
        )
    data["paths"] = dict(paths)
    data["months"] = dict(months)
    data["commit_markers"] = dict(markers)
    return data


def prose_counts(data):
    months = data["months"]
    old, new = data["september"], data["december"]
    total = new["merged"] - old["merged"]
    if sum(months.values()) != total:
        raise ValueError("Timeline and merge totals differ")
    overlap = data["review_overlap"]
    movement = data["issue_transitions"]
    values = {
        "HeaderDrop": data["february"]["public_headers"] - old["public_headers"],
        "SourceGain": f"{old['src_c'] - data['february']['src_c']:,}",
        "FirstCommits": data["february"]["commits"],
        "FirstCases": data["february"]["cmocka"],
        "FirstTests": data["february"]["registered"],
        "MiddleTests": old["registered"],
        "MissedMerges": old["merged"] - old["subject_matches"],
        "Followup": total,
        "GameChanges": data["paths"]["src/"],
        "TrackerChanges": data["paths"][".beads/"],
        "Claude": data["commit_markers"]["Co-authored-by: Claude"],
        "CopilotOnly": overlap["copilot"],
        "WithQodo": overlap["copilot+qodo"],
        "WithCursor": overlap["copilot+cursor"],
        "AllThree": overlap["copilot+cursor+qodo"],
        "FirstLedger": sum(old["missions"].values()),
        "LastLedger": sum(new["missions"].values()),
        "LastTests": new["registered"],
        "ExtraDates": new["days"] - old["days"],
        "FirstClosed": old["beads"]["closed"],
        "FirstOpen": old["beads"]["open"],
        "FirstIssues": sum(old["beads"].values()),
        "Retired": movement["open -> closed"],
        "StillOpen": movement["open -> open"],
        "Additional": sum(n for k, n in movement.items() if k.startswith("absent ->")),
        "NewClosed": movement["absent -> closed"],
        "ChangeClosed": new["beads"]["closed"] - old["beads"]["closed"],
    }
    for month, label in enumerate(("September", "October", "November", "December"), 9):
        values[label] = months[f"2026-{month:02d}"]
    return values


def comparison(data):
    print("% Generated by make docs-gen from docs/study/measurements.json")
    for key, count in prose_counts(data).items():
        print(r"\newcommand{\Study" + key + "}{" + str(count) + "}")
    print(r"\newcommand{\StudyRows}{%")
    snapshots = [data[name] for name in REVISIONS]
    for label, key in (
        ("Distinct author dates", "days"),
        ("Reachable commits", "commits"),
        ("Merged PRs (GitHub)", "merged"),
        ("Matching commit subjects", "subject_matches"),
        ("Decision records", "adrs"),
        ("Workflow files", "workflows"),
        ("Game C lines", "src_c"),
        ("Public header lines", "public_headers"),
        ("Test C lines", "test_c"),
        ("CMocka registrations", "cmocka"),
        ("CTest entries", "registered"),
        ("Enabled entries", "enabled"),
        ("Closed issues", "beads"),
        ("Recorded missions", "missions"),
    ):
        values = []
        for snapshot_data in snapshots:
            value = snapshot_data[key]
            if key == "beads":
                value = value["closed"]
            if key == "missions" and value is not None:
                value = sum(value.values())
            values.append(value)
        cells = ["---" if n is None else f"{n:,}" for n in values]
        print(" & ".join([label, *cells, f"{values[2] - values[1]:+,}"]) + r" \\")
    print("}")
    print(r"\newcommand{\StudyReviewRows}{%")
    previous = 0
    for label, point in zip((r"Through \#64", r"\#65--228", r"\#229--288"), snapshots):
        counts = point["interval_reviews"]
        values = [
            point["merged"] - previous,
            *(counts[k] for k in (*FIELDS[2:], "none")),
        ]
        print(" & ".join([label, *map(str, values)]) + r" \\")
        previous = point["merged"]
    print("}")
    labels = {
        ".beads/": "Issue records",
        "docs/": "Documentation",
        "tests/": "Tests",
        ".github/workflows/": "CI workflows",
        "src/": "Game source",
        "packaging/": "Packaging",
        "include/": "Public headers",
        "original/": "X11 archive",
    }
    print(r"\newcommand{\StudyPaths}{%")
    print(
        ",%\n".join(
            f"{i}/{data['paths'][path]}/{label}"
            for i, (path, label) in enumerate(labels.items())
        )
        + "%"
    )
    print("}")


def main(args):
    if args == ["github"]:
        commits = set(run("git", "rev-list", REVISIONS["december"]).splitlines())
        pages = json.loads(
            run("gh", "api", "graphql", "--paginate", "--slurp", "-f", "query=" + QUERY)
        )
        text = github_table(pages, commits)
        read_merges(text)
        print(text, end="")
    elif args == ["measure"]:
        merges = read_merges((DATA / "merges.tsv").read_text())
        print(json.dumps(collect(merges), indent=2, sort_keys=True))
    elif args == ["table"]:
        comparison(json.loads((DATA / "measurements.json").read_text()))
    else:
        raise SystemExit("Expected github, measure or table")


if __name__ == "__main__":
    main(sys.argv[1:])
