"""Check the Perl fallback after regenerating the tracked Beads hooks."""

from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


HOOKS = Path(__file__).resolve().parents[1] / '.beads' / 'hooks'


@unittest.skipUnless(shutil.which('perl'), 'Perl fallback unavailable')
class BeadsHooks(unittest.TestCase):
    def test_child_exit_142_is_not_a_timeout(self):
        with tempfile.TemporaryDirectory() as directory:
            # Isolate PATH from timeout/gtimeout and the real issue store.
            root = Path(directory)
            (root / 'perl').symlink_to(shutil.which('perl'))
            bd = root / 'bd'
            bd.write_text('#!/bin/sh\nexit 142\n', encoding='utf-8')
            bd.chmod(0o700)
            for name in ('pre-commit', 'pre-push', 'prepare-commit-msg',
                         'post-merge', 'post-checkout'):
                with self.subTest(hook=name):
                    result = subprocess.run(
                        ['/bin/sh', HOOKS / name], cwd=root,
                        env={'PATH': directory, 'HOME': directory},
                        capture_output=True, text=True, timeout=10, check=False)
                    self.assertEqual(result.returncode, 142, result.stderr)


if __name__ == '__main__':
    unittest.main()
