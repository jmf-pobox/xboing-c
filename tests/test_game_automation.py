"""Test replay validation and failure evidence without touching a player profile."""

import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import game_automation as game


class GameAutomation(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.enterContext(patch.object(game, "OUTPUT", self.root / "evidence"))
        self.trace = self.root / "scenario.json"
        self.data = dict(version=1, mode="gameplay", seed=42, move=-20)

    def test_invalid_record_does_not_start_a_process(self):
        with patch.object(game, "exercise") as run:
            for edit in (
                dict(seed=True),
                dict(move=0),
                dict(move=101),
                dict(seed=-1),
                dict(seed=65536),
                dict(version=True),
                dict(mode="other"),
                dict(steps=[1]),
                dict(command="other"),
            ):
                with self.subTest(edit=edit), self.assertRaises(ValueError):
                    self.trace.write_text(json.dumps(self.data | edit))
                    game.replay(self.root, self.trace)
            self.trace.write_bytes(b" " * 4097)
            with self.assertRaises(ValueError):
                game.replay(self.root, self.trace)
            run.assert_not_called()

    def test_divergence_preserves_expected_record_and_cleans_home(self):
        self.trace.write_text(json.dumps(self.data | dict(steps=["expected"])))
        with patch.object(game.Scenario, "drive", return_value=["actual"]) as drive:
            with self.assertRaisesRegex(AssertionError, "diverged"):
                game.replay(self.root, self.trace)
        env = drive.call_args.args[1]
        self.assertFalse(Path(env["HOME"]).exists())
        self.assertEqual(env["HOME"], env["XDG_DATA_HOME"])
        self.assertNotIn("DISPLAY", env)
        self.assertNotIn("XBOING_SCORE_FILE", env)
        (failure,) = game.OUTPUT.glob("*/failure.json")
        self.assertIn("actual", json.loads(failure.read_text())["error"])
        self.assertEqual(
            json.loads(failure.with_name("scenario.json").read_text()),
            json.loads(self.trace.read_text()),
        )

    @unittest.skipUnless(
        os.getenv("XBOING_TEST_BUILD"), "requires Linux Nix test binaries"
    )
    def test_live_replay(self):
        build = Path(os.environ["XBOING_TEST_BUILD"]).resolve()
        game.exercise(build, "smoke", game.Scenario(42, -20))
        for move in (-100, 1, 100):
            game.exercise(build, "properties", game.Scenario(65535, move))
        game.exercise(build, "gameplay", game.Scenario(42, -20))
        (trace,) = game.OUTPUT.glob("gameplay-*/scenario.json")
        game.replay(build, trace)
        self.assertEqual(len(list(game.OUTPUT.glob("gameplay-*/paused-again.png"))), 2)


if __name__ == "__main__":
    unittest.main()
