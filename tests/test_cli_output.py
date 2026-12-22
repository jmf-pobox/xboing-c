"""Check terminal output from the actual game using a disposable profile."""

import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


@unittest.skipUnless(os.getenv("XBOING_TEST_BUILD"), "requires a built game")
class CliOutput(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.home = Path(temporary.name) / "José Smith"
        self.data = self.home / "data" / "xboing"
        self.data.mkdir(parents=True)
        self.game = Path(os.environ["XBOING_TEST_BUILD"]).resolve() / "xboing"
        self.env = dict(
            PATH=os.environ["PATH"],
            HOME=str(self.home),
            XDG_CONFIG_HOME=str(self.home / "config"),
            XDG_DATA_HOME=str(self.data.parent),
            XDG_DATA_DIRS=str(self.home / "share"),
            XBOING_LEVELS_DIR=str(self.home / "levels"),
            XBOING_SOUND_DIR=str(self.home / "sounds"),
            XBOING_SCORE_FILE=str(self.home / "global.json"),
        )
        for key in ("LD_LIBRARY_PATH", "DYLD_LIBRARY_PATH"):
            if key in os.environ:
                self.env[key] = os.environ[key]

    def output(self, flag):
        return subprocess.run(
            [self.game, flag],
            env=self.env,
            cwd=self.home,
            capture_output=True,
            encoding="utf-8",
            timeout=10,
        )

    def test_setup(self):
        result = self.output("-setup")
        self.assertEqual(result.returncode, 0, result.stderr)
        for key in (
            "HOME",
            "XDG_DATA_HOME",
            "XDG_CONFIG_HOME",
            "XBOING_SCORE_FILE",
            "XBOING_LEVELS_DIR",
            "XBOING_SOUND_DIR",
        ):
            self.assertIn(self.env[key], result.stdout)
        self.assertIn(str(self.data / "personal-scores.dat"), result.stdout)

    def test_reject_multiline_root(self):
        for setting in (
            "HOME",
            "XDG_DATA_HOME",
            "XDG_CONFIG_HOME",
            "XBOING_LEVELS_DIR",
            "XBOING_SOUND_DIR",
            "XBOING_SCORE_FILE",
        ):
            with self.subTest(setting=setting):
                old = self.env[setting]
                self.env[setting] = "bad\nsecond line"
                result = self.output("-setup")
                self.env[setting] = old
                self.assertNotIn("second line", result.stdout + result.stderr)
                self.assertIn("failed to initialize paths", result.stderr)
                self.assertIn(setting, result.stderr)
                self.assertIn("invalid", result.stderr)

    def test_distinguish_oversized_and_parent_paths(self):
        self.env["XBOING_LEVELS_DIR"] = "a" * 1100
        self.assertIn("XBOING_LEVELS_DIR is too long", self.output("-setup").stderr)
        self.env["XBOING_LEVELS_DIR"] = "../levels"
        self.assertIn("XBOING_LEVELS_DIR is invalid", self.output("-setup").stderr)

    def test_scores(self):
        scores = self.data / "personal-scores.dat"
        entry = dict(
            score=100, level=1, game_time=1, timestamp=1, user_id=1, name="N\x1bZ"
        )
        table = dict(
            version=1, master_name="M\x1bX", master_text="T\x7fY", entries=[entry]
        )
        scores.write_text(json.dumps(table), encoding="utf-8")
        result = self.output("-scores")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('Master: MX — "TY"', result.stdout)
        self.assertRegex(result.stdout, r"1\. NZ +100 +level +1")
        self.assertIn("No global scores", result.stdout)
        self.assertNotRegex(result.stdout + result.stderr, r"[\x1b\x7f]")
        scores.write_text("invalid", encoding="utf-8")
        self.assertIn("failed to read", self.output("-scores").stderr)

    def test_unicode_scores(self):
        scores = self.data / "personal-scores.dat"
        table = dict(
            version=1, master_name="Jos\u202eé", master_text="猫🎮", entries=[]
        )
        for escaped in (True, False):
            scores.write_text(json.dumps(table, ensure_ascii=escaped), encoding="utf-8")
            result = self.output("-scores")
            self.assertIn('Master: José — "猫🎮"', result.stdout)
            self.assertNotIn("\u202e", result.stdout)

    def test_invalid_unicode_escapes(self):
        scores = self.data / "personal-scores.dat"
        for escape in (r"\u00zz", r"\udc00", r"\ud800", r"\ud800\u1234"):
            with self.subTest(escape=escape):
                scores.write_text(
                    '{"version":1,"master_name":"' + escape + '","entries":[]}',
                    encoding="utf-8",
                )
                self.assertIn("failed to read", self.output("-scores").stderr)


if __name__ == "__main__":
    unittest.main()
