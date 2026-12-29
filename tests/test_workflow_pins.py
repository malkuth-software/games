#!/usr/bin/env python3
"""Every pin a workflow or action follows is written once and named exactly.

The class: a pin that drifts. An action taken by a moving tag (`@v4`) runs
whatever its owner publishes next; a GUI.Forms or template_harness commit
written into a workflow beside gui_forms.lock or harness.lock stays behind
when the lock moves, and a reusable workflow called at another commit runs
another harness than the jobs. So:

- P1: every `uses:` of another repository names a full 40-character commit;
- P2: a template_harness or gui_forms commit written in .github is the one
  harness.lock or gui_forms.lock names, and each lock holds exactly one
  repository and one full commit;
- P3: the checks themselves catch what they hunt (negative controls on
  synthetic text).
"""
from __future__ import annotations
from pathlib import Path
import re
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
USES = re.compile(r"^\s*-?\s*uses:\s*([^\s#]+)", re.MULTILINE)
REMOTE = re.compile(r"^(?P<repository>[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+)(?P<path>/[^@]*)?@(?P<ref>\S+)$")
FULL_COMMIT = re.compile(r"^[0-9a-f]{40}$")
# A repository's name followed, on the same line, by a 40-hex commit (uses: lines and inputs).
NAMED_COMMIT = re.compile(r"(?P<repository>malkuth-software/(?:template_harness|gui_forms))\S*?@(?P<commit>[0-9a-f]{40})")
HARNESS_INPUT = re.compile(r"^\s*harness_commit:\s*(?P<commit>\S+)", re.MULTILINE)


def lock(path: Path) -> tuple[str, str]:
    """The one repository and the one full commit a lock names."""
    text = path.read_text(encoding="utf-8")
    repositories = re.findall(r'^repository\s*=\s*"([^"]+)"', text, re.MULTILINE)
    commits = re.findall(r'^commit\s*=\s*"([^"]+)"', text, re.MULTILINE)
    if len(repositories) != 1 or len(commits) != 1 or not FULL_COMMIT.match(commits[0]):
        raise ValueError(path.name + " needs one repository line and one full commit line")
    return repositories[0], commits[0]


def unpinned(text: str) -> list[str]:
    """Each remote `uses:` whose ref is not a full commit (P1)."""
    found = []
    for reference in USES.findall(text):
        if reference.startswith("./") or reference.startswith("docker://"):
            continue
        match = REMOTE.match(reference)
        if match is None or not FULL_COMMIT.match(match.group("ref")):
            found.append(reference)
    return found


def stray_commits(text: str, locks: dict[str, str]) -> list[str]:
    """Each template_harness or gui_forms commit written here that its lock does not name (P2)."""
    found = []
    for match in NAMED_COMMIT.finditer(text):
        if locks.get(match.group("repository")) != match.group("commit"):
            found.append(match.group(0))
    harness = locks.get("malkuth-software/template_harness")
    for match in HARNESS_INPUT.finditer(text):
        if match.group("commit") != harness:
            found.append("harness_commit: " + match.group("commit"))
    return found


def workflow_files() -> list[Path]:
    return sorted(path for path in (ROOT / ".github").rglob("*") if path.suffix in (".yml", ".yaml"))


def current_locks() -> dict[str, str]:
    return dict(lock(ROOT / name) for name in ("gui_forms.lock", "harness.lock"))


class PinTests(unittest.TestCase):
    def test_p1_every_remote_action_names_a_full_commit(self) -> None:
        for path in workflow_files():
            with self.subTest(path=path.relative_to(ROOT).as_posix()):
                self.assertEqual(unpinned(path.read_text(encoding="utf-8")), [])

    def test_p2_written_commits_are_the_locked_ones(self) -> None:
        locks = current_locks()
        self.assertEqual(set(locks), {"malkuth-software/gui_forms", "malkuth-software/template_harness"})
        for path in workflow_files():
            with self.subTest(path=path.relative_to(ROOT).as_posix()):
                self.assertEqual(stray_commits(path.read_text(encoding="utf-8"), locks), [])

    def test_p3_the_checks_catch_what_they_hunt(self) -> None:
        commit = "a" * 40
        other = "b" * 40
        locks = {"malkuth-software/template_harness": commit, "malkuth-software/gui_forms": commit}
        self.assertEqual(unpinned("      - uses: actions/checkout@v4\n"), ["actions/checkout@v4"])
        self.assertEqual(unpinned("      - uses: actions/cache/save@0057852\n"), ["actions/cache/save@0057852"])
        self.assertEqual(unpinned("    uses: owner/repo/.github/workflows/x.yml@main\n"),
                         ["owner/repo/.github/workflows/x.yml@main"])
        self.assertEqual(unpinned("      - uses: ./.github/actions/harness-checkout\n"
                                  "      - uses: actions/checkout@" + commit + " # v4.4.0\n"), [])
        moved = ("    uses: malkuth-software/template_harness/.github/workflows/w.yml@" + other + "\n"
                 "      harness_commit: " + other + "\n")
        self.assertEqual(len(stray_commits(moved, locks)), 2)
        kept = moved.replace(other, commit)
        self.assertEqual(stray_commits(kept, locks), [])
        with tempfile.TemporaryDirectory() as folder:
            bad = Path(folder) / "x.lock"
            bad.write_text('repository = "o/r"\ncommit = "PIN_ME"\n', encoding="utf-8")
            with self.assertRaises(ValueError):
                lock(bad)


if __name__ == "__main__":
    unittest.main()
