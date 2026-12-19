"""Exercise developer tools without a model call or a display."""

import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
with patch.dict(sys.modules, anthropic=Mock(), yaml=Mock()):
    import gen_cursors
    import llm_compare
    import visual_check


class ScriptPaths(unittest.TestCase):
    def test_inputs(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as inside, tempfile.TemporaryDirectory() as outside:
            for name, reader in [('image.png', llm_compare.encode_image),
                                 ('cursor.bdf', gen_cursors.parse_bdf)]:
                local = Path(inside) / name
                external = Path(outside) / name
                external.write_bytes(b'')
                local.symlink_to(external)
                with self.assertRaises(ValueError):
                    reader(local)
                with self.assertRaises(ValueError):
                    reader(external)
                local.unlink()
                local.write_bytes(b'')
                reader(local)

    def test_report(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as inside, tempfile.TemporaryDirectory() as outside:
            link = Path(inside) / 'link'
            link.symlink_to(outside)
            with self.assertRaises(ValueError):
                visual_check.write_report([], link / 'report.md', Path('test.yaml'))
            self.assertFalse((Path(outside) / 'report.md').exists())
            report = Path(inside) / 'reports/report.md'
            visual_check.write_report([], report, Path('test.yaml'))
            self.assertTrue(report.is_file())

    def test_manifest(self):
        with tempfile.TemporaryDirectory() as outside:
            manifest = Path(outside) / 'bad.yaml'
            manifest.touch()
            with patch.object(sys, 'argv', ['visual_check.py', str(manifest)]), \
                    patch.object(visual_check, 'PYTHON', Path(sys.executable)):
                self.assertEqual(visual_check.main(), 2)
                visual_check.yaml.safe_load.assert_not_called()

    def test_capture(self):
        with patch.object(visual_check.subprocess, 'run') as run:
            with self.assertRaises(ValueError):
                visual_check.run_capture({'name': 'test', 'capture': {'script': '/bin/true'}})
            run.assert_not_called()


if __name__ == '__main__':
    unittest.main()
