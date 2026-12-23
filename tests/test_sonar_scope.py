"""Check the two SonarScanner configurations without uploading source."""

from configparser import ConfigParser
from pathlib import Path
import subprocess
import runpy
import unittest


class SonarScope(unittest.TestCase):
    def test_archive_commands(self):
        root = Path(__file__).resolve().parents[1]
        archive = root / "original"
        commands = runpy.run_path(str(root / "scripts/sonar_archive.py"))[
            "archive_commands"
        ]()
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
            self.assertIn("-I./include", args)
            self.assertEqual(args[-2:], ["-c", entry["file"]])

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
