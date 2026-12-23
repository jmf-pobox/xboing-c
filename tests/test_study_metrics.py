"""Offline checks for the modernization study's measurement conventions."""

from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import re
import tempfile
import unittest
from unittest.mock import patch

from scripts import study_metrics as study


class StudyMetrics(unittest.TestCase):
    def test_index_partitions_every_followup_merge(self):
        rows = study.read_merges((study.DATA / "merges.tsv").read_text())
        report = (study.DATA.parent / "MODERNIZATION_CASE_STUDY.tex").read_text()
        ranges = re.findall(r"\\StudyRange\{(\d+)\}\{(\d+)\}\{(\d+)\}", report)
        indexed = []
        for first, last, example in ranges:
            numbers = range(int(first), int(last) + 1)
            self.assertIn(int(example), numbers)
            indexed.extend(numbers)
        self.assertEqual(
            indexed, sorted(r["number"] for r in rows.values() if r["number"] > 228)
        )

    def test_reviews_count_once_before_merge(self):
        review = {"author": {"login": "cursor"}, "submittedAt": "2026-10-01T10:00:00Z"}
        late = {
            "author": {"login": "qodo-code-review"},
            "submittedAt": "2026-10-01T12:00:00Z",
        }
        pr = {
            "number": 1,
            "mergedAt": "2026-10-01T11:00:00Z",
            "mergeCommit": {"oid": "a" * 40},
            "reviews": {
                "totalCount": 4,
                "nodes": [review, review, late, dict(review, author=None)],
            },
        }
        self.assertEqual(study.reviewers(pr), [0, 1, 0])
        page = {"data": {"repository": {"pullRequests": {"nodes": [pr]}}}}
        with patch.object(study, "run", side_effect=["a" * 40, json.dumps([page])]):
            output = io.StringIO()
            with redirect_stdout(output):
                study.main(["github"])
            self.assertEqual(
                study.read_merges(output.getvalue())["a" * 40]["cursor"], 1
            )
        self.assertFalse(study.read_merges(study.github_table([page], set())))
        pr["reviews"]["totalCount"] = 101
        extra = dict(review, author={"login": "qodo-code-review"})
        pages = [
            {"data": {"repository": {"pullRequest": {"reviews": {"nodes": nodes}}}}}
            for nodes in ([review] * 100, [extra])
        ]
        with patch.object(study, "run", return_value=json.dumps(pages)):
            self.assertEqual(study.reviewers(pr), [0, 1, 1])
        with patch.object(study, "run", return_value=json.dumps(pages[:1])):
            with self.assertRaises(ValueError):
                study.reviewers(pr)

    def test_committed_comparison(self):
        data = json.loads((study.DATA / "measurements.json").read_text())
        rows = study.read_merges((study.DATA / "merges.tsv").read_text())
        self.assertEqual(len(rows), len(set(r["number"] for r in rows.values())))
        self.assertEqual(len(rows), data["december"]["merged"])
        self.assertEqual(data["december"]["merged"] - data["september"]["merged"], 59)
        self.assertEqual(sum(data["issue_transitions"].values()), 327)
        self.assertEqual(data["september"]["disabled"], ["test_attract_screenshots"])
        self.assertEqual(data["december"]["disabled"], [])
        self.assertEqual(len(data["added_tests"]), 9)
        output = io.StringIO()
        with redirect_stdout(output):
            study.main(["table"])
        self.assertEqual(output.getvalue(), (study.DATA / "comparison.tex").read_text())

    def test_duplicate_rows_rejected(self):
        rows = (study.DATA / "merges.tsv").read_text().splitlines()
        with self.assertRaises(ValueError):
            study.read_merges("\n".join(rows + [rows[1]]))
        with self.assertRaises(ValueError):
            study.read_merges("unexpected header")
        with self.assertRaises(ValueError):
            study.read_merges(rows[0] + "\n" + rows[1][:-1] + "2")

    def test_timeline_uses_measured_counts(self):
        data = json.loads((study.DATA / "measurements.json").read_text())
        data["months"]["2026-10"] += 1
        data["months"]["2026-12"] -= 1
        data["paths"]["src/"] = 13
        data["february"]["public_headers"] += 1
        data["february"]["src_c"] += 1
        data["commit_markers"]["Co-authored-by: Claude"] = 15
        output = io.StringIO()
        with redirect_stdout(output):
            study.comparison(data)
        self.assertIn(r"\newcommand{\StudyOctober}{3}", output.getvalue())
        self.assertIn(r"\newcommand{\StudyDecember}{40}", output.getvalue())
        self.assertIn(r"\newcommand{\StudyGameChanges}{13}", output.getvalue())
        self.assertIn(r"\newcommand{\StudyHeaderDrop}{324}", output.getvalue())
        self.assertIn(r"\newcommand{\StudySourceGain}{8,924}", output.getvalue())
        self.assertIn(r"\newcommand{\StudyClaude}{15}", output.getvalue())

    def test_reconstruction(self):
        # Stand in for history and external tools in shallow CI checkouts.
        # make study-check exercises the same path with all three real trees.
        first, middle, last = study.REVISIONS.values()
        history = [
            f"{first} 2026-02-26 Merge pull request #64",
            f"{middle} 2026-09-26 subject (#228)",
            f"{last} 2026-12-23 subject (#288)",
        ]

        def command(tool, *args):
            if tool == "git":
                if args[0] == "log":
                    return "\n".join(
                        history[: [first, middle, last].index(args[-1]) + 1]
                    )
                if args[0] == "archive":
                    tree = args[2].parent / "src-tree"
                    for name in (".beads", "docs", "tests"):
                        (tree / name).mkdir()
                    state = "closed" if args[-1] == last else "open"
                    (tree / ".beads/issues.jsonl").write_text(
                        json.dumps({"id": "test", "status": state})
                    )
                    (tree / "docs/DESIGN.md").write_text(
                        "## ADR-001: Example\nSee ADR-002"
                    )
                    (tree / "tests/example.c").write_text(
                        " cmocka_unit_test(example),\n"
                    )
                    return ""
                if args[0] == "show":
                    return "2026-12-23\nCo-authored-by: Claude"
                if args[0] == "diff":
                    return "src/a.c\nsrc/b.c\ntests/c.c"
            if tool in ("cmake", "tar"):
                return ""
            if tool == "ctest":
                return json.dumps(
                    {
                        "tests": [
                            {
                                "name": "sample",
                                "properties": [{"name": "DISABLED", "value": True}],
                            }
                        ]
                    }
                )
            if tool == "cloc":
                return json.dumps({"C": {"code": 10}, "C/C++ Header": {"code": 2}})
            self.fail((tool, args))

        with (
            tempfile.TemporaryDirectory() as tmp,
            patch.object(study, "run", command),
            patch.object(study, "DATA", Path(tmp)),
        ):
            (Path(tmp) / "merges.tsv").write_text(
                "\t".join(study.FIELDS) + f"\n288\t{last}\t1\t0\t1\n"
            )
            output = io.StringIO()
            with redirect_stdout(output):
                study.main(["measure"])
            result = json.loads(output.getvalue())
            self.assertEqual(result["december"]["enabled"], 0)
            self.assertEqual(result["december"]["cmocka"], 1)
            self.assertEqual(result["december"]["adrs"], 1)
            self.assertEqual(result["december"]["subject_matches"], 2)
            self.assertEqual(result["paths"], {"src/": 1, "tests/": 1})
            self.assertEqual(result["review_overlap"], {"copilot+qodo": 1})
            self.assertEqual(result["issue_transitions"], {"open -> closed": 1})
            with self.assertRaises(ValueError):
                study.collect({})
