#!/usr/bin/env python3
"""tools/timing_proof.py: a timing test runs exactly while its inputs differ from the recorded proof.

Fixtures cover the class: the digest follows every input file, the pins and the
GUI.Forms commit the build linked, and nothing else (a proof file, a cache); a
tree whose linked commit is unknown has no digest; the gate skips with 77 on a
match and runs otherwise,
a pass never writes the proof but prints the command that does, and every
registered timing test names a unit that exists.
"""
from __future__ import annotations
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import re
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("timing_proof", ROOT / "tools" / "timing_proof.py")
assert SPEC is not None and SPEC.loader is not None
proof = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(proof)
REGISTRATION = re.compile(r"\bgames_timing_test\s*\(\s*NAME\s+(\S+)\s+UNIT\s+(\S+)")


def tree(root: Path) -> None:
    for name, text in {"games/g/src/a.cpp": "int a;\n", "games/g/build.cmake": "# g\n", "src/music/b.hpp": "int b;\n",
                       "devkit.toml": "minimum = \"1.0.6\"\n", "harness.lock": "commit = \"2\"\n",
                       proof.RESOLVED_RECORD: json.dumps({"revision": "a" * 40})}.items():
        (root / name).parent.mkdir(parents=True, exist_ok=True)
        (root / name).write_text(text, encoding="utf-8")


def gate(root: Path, code: int) -> tuple[int, str]:
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        status = proof.gate(root, "g_cost", "games/g", ["games/g", "src/music"],
                            [sys.executable, "-c", "raise SystemExit(" + str(code) + ")"])
    return status, out.getvalue()


class TimingProof(unittest.TestCase):
    def test_digest_follows_every_input_and_nothing_else(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            tree(root)
            first = proof.digest(root, ["games/g", "src/music"])
            (root / "games/g/timing_proof.json").write_text("{}", encoding="utf-8")
            (root / "games/g/src/__pycache__").mkdir()
            (root / "games/g/src/__pycache__/x.pyc").write_bytes(b"x")
            self.assertEqual(first, proof.digest(root, ["games/g", "src/music"]))
            (root / "games/g/src/a.cpp").write_bytes(b"int a;\r\n")
            self.assertEqual(first, proof.digest(root, ["games/g", "src/music"]), "CRLF reads as LF")
            for name in ("src/music/b.hpp", "devkit.toml", "harness.lock"):
                before = proof.digest(root, ["games/g", "src/music"])
                (root / name).write_text((root / name).read_text() + "// changed\n", encoding="utf-8")
                self.assertNotEqual(before, proof.digest(root, ["games/g", "src/music"]), name)
            # The linked GUI.Forms moves while every committed file stays: a new digest.
            before = proof.digest(root, ["games/g", "src/music"])
            (root / proof.RESOLVED_RECORD).write_text(json.dumps({"revision": "b" * 40}), encoding="utf-8")
            moved = proof.digest(root, ["games/g", "src/music"])
            self.assertNotEqual(before, moved, "the linked revision")
            # Other fields of the record (the tag, the assets) are not the compiled code.
            (root / proof.RESOLVED_RECORD).write_text(json.dumps({"revision": "b" * 40, "tag": "x"}),
                                                       encoding="utf-8")
            self.assertEqual(moved, proof.digest(root, ["games/g", "src/music"]))

    def test_an_unknown_linked_revision_has_no_digest(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            tree(root)
            for record in (None, json.dumps({"revision": "a" * 12}), json.dumps({"tag": "build-x"}), "[]"):
                with self.subTest(record=record):
                    path = root / proof.RESOLVED_RECORD
                    if record is None:
                        path.unlink()
                    else:
                        path.write_text(record, encoding="utf-8")
                    with self.assertRaises(SystemExit):
                        proof.digest(root, ["games/g", "src/music"])

    def test_gate_runs_unproven_code_and_skips_proven_code(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            tree(root)
            status, said = gate(root, 0)
            self.assertEqual(0, status)
            self.assertIn("no timing proof", said)
            self.assertIn("tools/timing_proof.py record", said)
            self.assertFalse((root / "games/g/timing_proof.json").exists(), "a pass does not record itself")
            proof.record(root, "g_cost", "games/g", ["games/g", "src/music"], "2026-12-14")
            status, said = gate(root, 1)
            self.assertEqual(proof.SKIP, status)
            self.assertIn("proven on 2026-12-14", said)
            (root / "src/music/b.hpp").write_text("int c;\n", encoding="utf-8")
            status, said = gate(root, 1)
            self.assertEqual(1, status)
            self.assertIn("inputs changed", said)
            self.assertNotIn("record", said.split("running.")[-1])

    def test_every_registered_timing_test_has_its_unit(self) -> None:
        found = 0
        for path in [ROOT / "CMakeLists.txt", *ROOT.glob("cmake/*.cmake"), *ROOT.glob("games/*/build.cmake"),
                     *ROOT.glob("shared/*/build.cmake")]:
            text = "\n".join(line for line in path.read_text(encoding="utf-8").splitlines()
                              if not line.lstrip().startswith("#"))
            for name, unit in REGISTRATION.findall(text):
                found += 1
                self.assertTrue((ROOT / unit).is_dir(), name + " names unit " + unit)
        self.assertGreater(found, 0)


if __name__ == "__main__":
    unittest.main()
