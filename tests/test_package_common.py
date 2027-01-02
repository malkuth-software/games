"""The packages' record of the GUI.Forms build they link (tools/package_common.py toolkit_revision).

The class: a package-manifest.json naming a GUI.Forms commit other than the
one whose SDK the build linked. The revision comes only from the devkit
harness's resolved record; every way of naming something else (no record, a
short or malformed revision, a stale source pin left beside it) is refused,
never guessed.

Run: python3 -B -m unittest discover -s tests -p test_package_common.py (CI runs every tests/test_*.py)
"""
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from package_common import RESOLVED_RECORD, toolkit_revision  # noqa: E402

RESOLVED = "1604fb1e5f078c7691e7d2d4674eb4c84ae8a90a"


class ToolkitRevisionTests(unittest.TestCase):
    def workspace(self, record):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        if record is not None:
            path = root / RESOLVED_RECORD
            path.parent.mkdir(parents=True)
            path.write_text(record if isinstance(record, str) else json.dumps(record), encoding="utf-8")
        return root

    def test_the_resolved_revision_is_recorded(self):
        root = self.workspace({"repository": "malkuth-software/gui_forms", "tag": "build-" + RESOLVED,
                               "revision": RESOLVED, "version": "1.0.6"})
        self.assertEqual(toolkit_revision(root), RESOLVED)

    def test_no_record_is_refused(self):
        with self.assertRaisesRegex(RuntimeError, "resolve GUI.Forms first"):
            toolkit_revision(self.workspace(None))

    def test_a_stale_source_pin_is_not_read(self):
        # The source pin this checkout once had (gui_forms.lock, 1604fb1e5): beside no
        # record it names nothing the build linked, so it is refused rather than recorded.
        root = self.workspace(None)
        (root / "gui_forms.lock").write_text(
            'repository = "malkuth-software/gui_forms"\ncommit = "1604fb1e5f078c7691e7d2d4674eb4c84ae8a90a"\n',
            encoding="utf-8")
        with self.assertRaises(RuntimeError):
            toolkit_revision(root)

    def test_a_short_or_missing_revision_is_refused(self):
        for record in ({"revision": RESOLVED[:12]}, {"revision": RESOLVED.upper()}, {"tag": "build-" + RESOLVED},
                       {"revision": 7}, [RESOLVED]):
            with self.subTest(record=record):
                with self.assertRaisesRegex(RuntimeError, "no full GUI.Forms commit"):
                    toolkit_revision(self.workspace(record))


if __name__ == "__main__":
    unittest.main()
