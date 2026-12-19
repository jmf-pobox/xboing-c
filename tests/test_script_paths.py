"""Exercise developer tools without a model call or a display."""

import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
with patch.dict(sys.modules, yaml=Mock()):
    import gen_cursors
    import visual_check


class ScriptPaths(unittest.TestCase):
    def test_inputs(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as inside, tempfile.TemporaryDirectory() as outside:
            def read_image(path):
                pair = dict(name='test', a=path, b=path, expected='equivalent')
                response = {'parsed': {'verdict': 'equivalent'}}
                with patch.object(visual_check, 'run_compare', return_value=response):
                    self.assertEqual(visual_check.evaluate_pair(pair, False)['status'], 'pass')

            for name, reader in [('image.png', read_image),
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

    def test_capture_arguments(self):
        capture = dict(script='scripts/visual_capture.sh', args=['modern', 'intro', '.tmp/visual-check/out'])
        with patch.object(visual_check.subprocess, 'run') as run:
            visual_check.run_capture(dict(name='intro', capture=capture))
            run.assert_called_once_with([str(ROOT / 'scripts/visual_capture.sh'), 'modern', 'intro',
                                         str(ROOT / '.tmp/visual-check/out')], check=True)
            capture['args'][2] = 'scripts'
            with self.assertRaises(ValueError):
                visual_check.run_capture(dict(name='intro', capture=capture))
            run.assert_called_once()

    def test_manifest_image_escape(self):
        pair = dict(name='bad', a='../outside.png', b='test.png', expected='equivalent')
        with patch.object(sys, 'argv', ['visual_check.py']), \
                patch.object(visual_check, 'PYTHON', Path(sys.executable)), \
                patch.object(visual_check.yaml, 'safe_load', return_value={'pairs': [pair]}), \
                patch.object(visual_check, 'run_compare') as compare:
            self.assertEqual(visual_check.main(), 2)
            compare.assert_not_called()

    def test_cursor_cli_rejects_wrong_extension(self):
        with patch.object(sys, 'argv', ['gen_cursors.py', 'README.md']):
            with self.assertRaisesRegex(SystemExit, 'Expected .bdf'):
                gen_cursors.main()


if __name__ == '__main__':
    unittest.main()
