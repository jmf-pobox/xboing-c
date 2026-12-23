"""Check the two SonarScanner configurations without uploading source."""

from configparser import ConfigParser
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import runpy
import subprocess
import unittest
from unittest.mock import patch


class SonarScope(unittest.TestCase):
    def test_archive_commands(self):
        root = Path(__file__).resolve().parents[1]
        archive = root / "original"
        output = io.StringIO()
        with redirect_stdout(output):
            runpy.run_path(str(root / "scripts/sonar_archive.py"), run_name="__main__")
        commands = json.loads(output.getvalue())
        tracked = subprocess.check_output(
            ["git", "ls-files", "*.c"], cwd=archive, text=True
        ).splitlines()
        self.assertIn("audio/LINUXaudio.c", tracked)
        self.assertIn("test_blocks.c", tracked)
        self.assertCountEqual([entry["file"] for entry in commands], tracked)
        for entry in commands:
            self.assertEqual(entry["directory"], str(archive))
            args = entry["arguments"]
            self.assertEqual(args[0], "/usr/bin/gcc")
            self.assertIn('-DLEVEL_INSTALL_DIR="../levels"', args)
            if entry["file"].startswith("audio/"):
                self.assertIn("-iquote./include", args)
                self.assertNotIn("-I./include", args)
                self.assertIn(f'-DAUDIO_FILE="{entry["file"]}"', args)
            else:
                self.assertIn("-I./include", args)
            self.assertEqual(args[-2:], ["-c", entry["file"]])

    def test_reject_unexpected_archive_recipe(self):
        script = Path(__file__).resolve().parents[1] / "scripts/sonar_archive.py"
        generate = runpy.run_path(str(script))["archive_commands"]
        for recipe in ("clang -c main.c -o main.o", "gcc -c other.c -o other.o"):
            with patch.object(subprocess, "check_output", return_value=recipe):
                with self.assertRaisesRegex(
                    ValueError, "Unexpected archive compile recipe"
                ):
                    generate()

    def test_docker_build_inputs(self):
        apt = Path(__file__).resolve().parents[1] / "packaging" / "apt"
        build = apt / "apt.dockerfile"
        self.assertTrue(build.is_file())
        self.assertTrue(build.with_suffix(".dockerfile.dockerignore").is_file())
        self.assertEqual(list(apt.glob("Dockerfile.*.dockerignore")), [])
        self.assertFalse((apt / "Dockerfile.dockerignore").exists())

    def test_project_boundaries(self):
        # Keep tests, packaging and workflows in the maintained project.
        for name, key, sources, exclusions in (
            (
                "maintained",
                "jmf-pobox_xboing-c",
                ".",
                "original/**,**/*.png,**/*.wav,**/*.au,**/*.gif,**/*.pdf,**/*.ttf",
            ),
            ("original", "jmf-pobox_xboing-c-original", "original", ""),
        ):
            with self.subTest(name=name):
                path = Path(__file__).resolve().parents[1] / f"sonar-{name}.properties"
                config = ConfigParser(interpolation=None)
                config.optionxform = str
                config.read_string("[scan]\n" + path.read_text(encoding="utf-8"))
                expected = {
                    "sonar.organization": "jmf-pobox",
                    "sonar.region": "us",
                    "sonar.projectKey": key,
                    "sonar.sources": sources,
                }
                if exclusions:
                    expected["sonar.exclusions"] = exclusions
                if name == "original":
                    expected["sonar.cfamily.compile-commands"] = (
                        "build/sonar/archive.json"
                    )
                if name == "maintained":
                    expected.update(
                        {
                            "sonar.python.version": "3.12,3.13,3.14",
                            "sonar.tests": "tests",
                            "sonar.test.inclusions": "tests/**/*.py,tests/**/*.rb",
                        }
                    )
                self.assertEqual(dict(config["scan"]), expected)


if __name__ == "__main__":
    unittest.main()
