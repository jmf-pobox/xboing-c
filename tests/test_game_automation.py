"""Test replay validation and failure evidence without touching a player profile."""

import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import game_automation as game


class GameAutomation(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.enterContext(patch.object(game, "OUTPUT", self.root / "evidence"))
        self.trace = game.OUTPUT / "gameplay-test" / "scenario.json"
        self.trace.parent.mkdir(parents=True)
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

    def test_reject_external_and_linked_record(self):
        other = self.root / "scenario.json"
        other.write_text(json.dumps(self.data))
        self.trace.symlink_to(other)
        with patch.object(game, "exercise") as run:
            for name in (other, self.trace):
                with self.assertRaises(ValueError):
                    game.replay(self.root, name)
            run.assert_not_called()

    def test_checkout_resources(self):
        env = game.isolated_env(self.root)
        share = Path(env["XDG_DATA_DIRS"]) / "xboing"
        self.assertEqual(share.resolve(), Path("assets").resolve())
        self.assertEqual(Path(env["XBOING_LEVELS_DIR"]), Path("levels").resolve())
        self.assertEqual(Path(env["XBOING_SOUND_DIR"]), Path("sounds").resolve())

    def test_make_entry_points(self):
        for mode in ("smoke", "gameplay", "properties", "stress", "replay"):
            output = subprocess.check_output(["make", "-n", mode], text=True)
            self.assertIn(
                f'scripts/game_automation.py "{os.environ.get("BUILD_DIR", "build")}" {mode}',
                output,
            )
        output = subprocess.check_output(["make", "-n", "capture-window"], text=True)
        self.assertIn("scripts/visual_capture.sh window", output)

    @unittest.skipUnless(
        os.getenv("XBOING_TEST_BUILD"), "requires Linux Nix test binaries"
    )
    def test_direct_scenarios_repeat_without_installed_assets(self):
        driver = (
            Path(os.environ["XBOING_TEST_BUILD"]).resolve()
            / "tests/test_replay_gameplay"
        )
        env = dict(
            PATH=os.environ["PATH"],
            SDL_AUDIODRIVER="dummy",
            SDL_VIDEODRIVER="dummy",
            XDG_DATA_DIRS=str(self.root),
            XBOING_LEVELS_DIR=str(self.root),
            XBOING_SOUND_DIR=str(self.root),
        )
        for seed in (12, 34):
            result = subprocess.run(
                [driver, "--scenario", str(seed), "10"],
                cwd=self.root,
                env=env,
                capture_output=True,
                text=True,
                timeout=20,
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("LOAD ", result.stdout)
        self.assertEqual(
            len(list(self.root.glob("scenario-data-*/xboing/save-info.dat"))), 2
        )

    def test_linked_evidence_ancestors(self):
        for name in ("build", "automation"):
            base = self.root / name
            target = base / "outside"
            output = base / "build" / "automation"
            target.mkdir(parents=True)
            link = output if name == "automation" else output.parent
            link.parent.mkdir(exist_ok=True)
            link.symlink_to(target, target_is_directory=True)
            trace = output / "gameplay-test" / "scenario.json"
            trace.parent.mkdir(parents=True)
            trace.write_text(json.dumps(self.data))
            with self.subTest(name=name), patch.object(game, "OUTPUT", output):
                with (
                    patch.object(game, "exercise") as run,
                    self.assertRaises(ValueError),
                ):
                    game.replay(self.root, trace)
                run.assert_not_called()
                with self.assertRaises(ValueError):
                    game.exercise(self.root, "smoke", game.Scenario(1, 1))

    @unittest.skipUnless(
        os.getenv("XBOING_TEST_BUILD"), "requires Linux Nix test binaries"
    )
    def test_driver_never_uses_inherited_saves(self):
        driver = (
            Path(os.environ["XBOING_TEST_BUILD"]).resolve()
            / "tests/test_replay_gameplay"
        )
        env = game.isolated_env(self.root)
        for name in (".xboing-savinf", ".xboing-savlev"):
            (self.root / name).write_text("sentinel")
        subprocess.run(
            [driver, "--scenario", "42", "10"],
            cwd=self.root,
            env=env,
            check=True,
            timeout=20,
        )
        for name in (".xboing-savinf", ".xboing-savlev"):
            self.assertEqual((self.root / name).read_text(), "sentinel")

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

    def invoke(self, *args):
        with patch.object(sys, "argv", ["game_automation.py", str(self.root), *args]):
            game.main()

    def test_replay_requires_exactly_one_path(self):
        with patch.object(game, "exercise") as run, patch.object(sys, "stderr"):
            for args in [("replay",), ("gameplay", "unexpected.json")]:
                with self.assertRaises(SystemExit) as error:
                    self.invoke(*args)
                self.assertEqual(error.exception.code, 2)
            run.assert_not_called()

    def test_stress_compares_successive_checkpoints(self):
        with patch.object(game, "exercise", return_value=["observed"]) as run:
            self.invoke("stress")
        self.assertEqual(run.call_count, 5)
        self.assertIsNone(run.call_args_list[0].args[-1])
        for call in run.call_args_list[1:]:
            self.assertEqual(call.args[-1], ["observed"])

    def test_pause_rejects_unchanged_or_inconsistent_message(self):
        for frames in [(1, 1, 2, 1), (1, 2, 2, 2), (1, 2, 3, 4)]:
            window = Mock()
            window.region.side_effect = frames
            with (
                patch("game_automation.time.monotonic", side_effect=[0, 6, 12]),
                self.assertRaisesRegex(AssertionError, "pause message"),
            ):
                game.check_pause(window)

    def test_slow_redraw(self):
        window = Mock()
        window.region.side_effect = [
            "restored",
            "paused",
            "paused",
            "resumed",
            "resumed",
            "paused",
        ]
        game.check_pause(window)
        self.assertEqual(window.region.call_count, 6)

    def test_reference_mismatch_is_bounded_and_keeps_the_difference(self):
        window = Mock(out=self.root)
        window.capture.return_value = self.root / "actual.png"
        window.tool.return_value = "0.50"
        with patch("game_session.time.monotonic", side_effect=[0, 10]):
            with self.assertRaisesRegex(AssertionError, "startup"):
                game.Window.expect_region(
                    window, "startup", "10x10+0+0", Path("ref.png")
                )
        self.assertIn(str(self.root / "startup-diff.png"), window.tool.call_args.args)

    def test_bad_driver_output(self):
        def emit(*args, **kwargs):
            kwargs["stdout"].write(output)

        for output in [
            "START 247 1 3\nPAUSE 167\nSAVE 167 42\nSAVE 167 42\nLOAD 167 42\n",
            "START 247 1 3\nPAUSE 300\nBALL 120 50\nSAVE 300 42\nLOAD 300 42\n",
            "START 247 1 3\nPAUSE 167\nBALL 120 50\nSAVE 167 42\nLOAD 167 43\n",
        ]:
            with (
                patch.object(game.subprocess, "run", side_effect=emit),
                self.assertRaises(AssertionError),
            ):
                game.Scenario(42, -20).drive(
                    self.root, {"HOME": str(self.root)}, self.root
                )

    @unittest.skipUnless(
        os.getenv("XBOING_TEST_BUILD"), "requires Linux Nix test binaries"
    )
    def test_live_replay(self):
        self.root = Path(os.environ["XBOING_TEST_BUILD"]).resolve()
        self.invoke("smoke")
        self.invoke("properties")
        self.invoke("gameplay")
        (trace,) = game.OUTPUT.glob("gameplay-*/scenario.json")
        self.invoke("replay", str(trace))
        self.assertEqual(len(list(game.OUTPUT.glob("gameplay-*/paused-again.png"))), 2)


if __name__ == "__main__":
    unittest.main()
