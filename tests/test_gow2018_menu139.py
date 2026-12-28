import contextlib
import io
from pathlib import Path
import tempfile
import unittest
from scripts.gow2018 import menu_content139


class MenuContent(unittest.TestCase):
    def scan(self, folder):
        log = io.StringIO()
        with contextlib.redirect_stdout(log):
            menu_content139(folder)
        return log.getvalue()

    def test_missing_is_different_from_partial(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            pack = root/'Patch.01.12.Texpack'
            pack.write_bytes(b'pack')
            report = self.scan(root)
            self.assertIn('incomplete=patch.01.12.texpack ', report)
            self.assertIn('absentProbes=patch.01.01.texpack', report)
            toc = root/'patch.01.12.texpack.toc'
            toc.touch()
            self.assertIn('packPairs=0', self.scan(root))
            toc.write_bytes(b'index')
            self.assertIn('packPairs=1 incomplete=none', self.scan(root))
            self.assertEqual(pack.read_bytes(), b'pack')

    def test_errors_do_not_break_launch(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertIn('unavailable', self.scan(Path(tmp)/'missing'))
