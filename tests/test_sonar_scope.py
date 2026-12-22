"""Check the two SonarScanner configurations without uploading source."""

from configparser import ConfigParser
from pathlib import Path
import unittest


class SonarScope(unittest.TestCase):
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
