"""The Windows package's target (tools/package_windows.py): its names and manifest follow the
architecture, x64 unless HARNESS_WINDOWS_ARCH or --arch names arm64.

Run: python3 -m unittest discover -s tests -p "test_*.py"
"""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import package_windows  # noqa: E402


class Architecture(unittest.TestCase):
    def test_the_default_is_the_named_target_else_x64(self):
        with mock.patch.dict(os.environ, {"HARNESS_WINDOWS_ARCH": "arm64"}):
            self.assertEqual(package_windows.default_arch(), "arm64")
        with mock.patch.dict(os.environ, {"HARNESS_WINDOWS_ARCH": ""}):
            self.assertEqual(package_windows.default_arch(), "x64")
        with mock.patch.dict(os.environ, {"HARNESS_WINDOWS_ARCH": "riscv"}):
            self.assertEqual(package_windows.default_arch(), "x64")

    def test_the_installer_is_named_by_its_target(self):
        written = {}

        def run(command, **keywords):
            return None

        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            bundle = output / "bundle"
            bundle.mkdir()
            with mock.patch.object(package_windows.subprocess, "run", side_effect=run), \
                    mock.patch.object(package_windows, "find_makensis", return_value="makensis"):
                package_windows.make_installer(bundle, output, "arm64")
            written = {path.name: path.read_text(encoding="utf-8") for path in output.glob("*.nsi")}
        self.assertEqual(len(written), 1)
        script = next(iter(written.values()))
        self.assertIn("-windows-arm64-setup.exe", script)
        self.assertNotIn("windows-x64", script)


class TrialBuildTests(unittest.TestCase):
    def test_every_packager_refuses_a_trial_build(self):
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "TRIAL").write_text("a trial build, never packaged", encoding="utf-8")
            for script, options in (("tools/package_linux.py", []), ("tools/package_windows.py", []),
                                    ("tools/package_macos.py", ["--runtime", "runtime"])):
                with self.subTest(script=script):
                    completed = subprocess.run([sys.executable, "-B", str(Path(__file__).resolve().parents[1] / script), "--build", folder, "--toolkit", "sdk",
                                                *options],
                                               cwd=folder, capture_output=True, text=True)
                    self.assertEqual(completed.returncode, 1)
                    self.assertEqual(completed.stderr.strip(), "a trial build, never packaged")
                    self.assertEqual([path.name for path in Path(folder).iterdir()], ["TRIAL"])


if __name__ == "__main__":
    unittest.main()
