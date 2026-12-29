#!/usr/bin/env python3
"""Every pin a workflow or action follows is written once, in its one form.

The class: a pin that drifts. An action taken by a moving tag (`@v4`) runs
whatever its owner publishes next; a commit of the devkit, GUI.Forms or
template_harness written into a workflow stays behind when its pin moves; a
GUI.Forms pin given in a form the resolver does not read (a source lock, a
short revision, a floor outside the major) builds against something other
than what devkit.toml says. So:

- P1: every `uses:` of another repository names a full 40-character commit;
- P2: harness.lock holds exactly one repository, gui_forms_devkit, and one
  full commit, and a gui_forms_devkit commit written in .github is that one;
  no GUI.Forms or template_harness commit is written in .github at all (the
  GUI.Forms build is the one devkit.toml resolves to, and the template_harness
  is the one that build's harness.lock pins);
- P3: devkit.toml's [gui_forms] is the devkit's minimum-version form: the
  GUI.Forms repository, an integer major, a major.minor.patch minimum within
  that major, a full minimum_revision, the channel main or stable and the
  four platforms; and no source lock (gui_forms.lock) is left beside it;
- P4: the checks themselves catch what they hunt (negative controls on
  synthetic text).
"""
from __future__ import annotations
from pathlib import Path
import re
import tempfile
import tomllib
import unittest

ROOT = Path(__file__).resolve().parents[1]
USES = re.compile(r"^\s*-?\s*uses:\s*([^\s#]+)", re.MULTILINE)
REMOTE = re.compile(r"^(?P<repository>[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+)(?P<path>/[^@]*)?@(?P<ref>\S+)$")
FULL_COMMIT = re.compile(r"^[0-9a-f]{40}$")
DEVKIT = "malkuth-software/gui_forms_devkit"
GUI_FORMS = "malkuth-software/gui_forms"
# A pinned repository's name followed, on the same line, by a 40-hex commit (uses: lines and inputs).
NAMED_COMMIT = re.compile(
    r"(?P<repository>malkuth-software/(?:gui_forms_devkit|gui_forms|template_harness))\b\S*?@(?P<commit>[0-9a-f]{40})")
COMMIT_INPUT = re.compile(r"^\s*(?:harness_commit|gui_forms_commit|revision):\s*['\"]?(?P<commit>[0-9a-f]{40})\b",
                          re.MULTILINE)
VERSION = re.compile(r"^(?P<major>[0-9]+)\.[0-9]+\.[0-9]+$")
CHANNELS = ("main", "stable")
PLATFORMS = ("linux-x64", "linux-arm64", "macos-arm64", "windows-x64")


def lock(path: Path) -> tuple[str, str]:
    """The one repository and the one full commit a lock names."""
    text = path.read_text(encoding="utf-8")
    repositories = re.findall(r'^repository\s*=\s*"([^"]+)"', text, re.MULTILINE)
    commits = re.findall(r'^commit\s*=\s*"([^"]+)"', text, re.MULTILINE)
    if len(repositories) != 1 or len(commits) != 1 or not FULL_COMMIT.match(commits[0]):
        raise ValueError(path.name + " needs one repository line and one full commit line")
    return repositories[0], commits[0]


def devkit_pin_errors(text: str) -> list[str]:
    """What devkit.toml's [gui_forms] lacks of the minimum-version form (P3)."""
    try:
        pin = tomllib.loads(text).get("gui_forms")
    except tomllib.TOMLDecodeError as error:
        return ["devkit.toml does not parse: " + str(error)]
    if not isinstance(pin, dict):
        return ["devkit.toml has no [gui_forms] table"]
    errors = []
    if pin.get("repository") != GUI_FORMS:
        errors.append("repository is not " + GUI_FORMS)
    major = pin.get("major")
    if not isinstance(major, int) or isinstance(major, bool) or major < 1:
        errors.append("major is not a positive integer")
    minimum = pin.get("minimum")
    match = VERSION.match(minimum) if isinstance(minimum, str) else None
    if match is None:
        errors.append("minimum is not major.minor.patch")
    elif isinstance(major, int) and int(match.group("major")) != major:
        errors.append("minimum " + minimum + " lies outside major " + str(major))
    revision = pin.get("minimum_revision")
    if not isinstance(revision, str) or not FULL_COMMIT.match(revision):
        errors.append("minimum_revision is not a full commit")
    if pin.get("channel") not in CHANNELS:
        errors.append("channel is not one of " + ", ".join(CHANNELS))
    platforms = pin.get("platforms")
    if not isinstance(platforms, list) or sorted(platforms) != sorted(PLATFORMS):
        errors.append("platforms are not " + ", ".join(PLATFORMS))
    return errors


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


def stray_commits(text: str, devkit_commit: str) -> list[str]:
    """Each pinned repository's commit written here that is not the devkit's locked one (P2)."""
    found = []
    for match in NAMED_COMMIT.finditer(text):
        if match.group("repository") != DEVKIT or match.group("commit") != devkit_commit:
            found.append(match.group(0))
    for match in COMMIT_INPUT.finditer(text):
        found.append(match.group(0).strip())
    return found


def workflow_files() -> list[Path]:
    return sorted(path for path in (ROOT / ".github").rglob("*") if path.suffix in (".yml", ".yaml"))


class PinTests(unittest.TestCase):
    def test_p1_every_remote_action_names_a_full_commit(self) -> None:
        for path in workflow_files():
            with self.subTest(path=path.relative_to(ROOT).as_posix()):
                self.assertEqual(unpinned(path.read_text(encoding="utf-8")), [])

    def test_p2_the_devkit_is_locked_once_and_nothing_else_is_written(self) -> None:
        repository, commit = lock(ROOT / "harness.lock")
        self.assertEqual(repository, DEVKIT)
        for path in workflow_files():
            with self.subTest(path=path.relative_to(ROOT).as_posix()):
                self.assertEqual(stray_commits(path.read_text(encoding="utf-8"), commit), [])

    def test_p3_devkit_toml_is_the_minimum_version_form(self) -> None:
        self.assertEqual(devkit_pin_errors((ROOT / "devkit.toml").read_text(encoding="utf-8")), [])
        self.assertFalse((ROOT / "gui_forms.lock").exists(), "a source lock beside devkit.toml")

    def test_p4_the_checks_catch_what_they_hunt(self) -> None:
        commit = "a" * 40
        other = "b" * 40
        self.assertEqual(unpinned("      - uses: actions/checkout@v4\n"), ["actions/checkout@v4"])
        self.assertEqual(unpinned("      - uses: actions/cache/save@0057852\n"), ["actions/cache/save@0057852"])
        self.assertEqual(unpinned("    uses: owner/repo/.github/workflows/x.yml@main\n"),
                         ["owner/repo/.github/workflows/x.yml@main"])
        self.assertEqual(unpinned("      - uses: ./.github/actions/devkit-checkout\n"
                                  "      - uses: actions/checkout@" + commit + " # v4.4.0\n"), [])
        # A devkit commit other than the locked one, a GUI.Forms or template_harness commit
        # at all, and a commit given as an input are each caught; the locked devkit is not.
        written = ("    uses: malkuth-software/gui_forms_devkit/.github/workflows/w.yml@" + other + "\n"
                   "    uses: malkuth-software/gui_forms/.github/actions/a@" + commit + "\n"
                   "    uses: malkuth-software/template_harness/.github/workflows/w.yml@" + commit + "\n"
                   "      harness_commit: " + commit + "\n"
                   "      revision: '" + other + "'\n")
        self.assertEqual(len(stray_commits(written, commit)), 5)
        self.assertEqual(stray_commits("    uses: malkuth-software/gui_forms_devkit/.github/workflows/w.yml@"
                                       + commit + "\n"
                                       "        revision: ${{ steps.resolved.outputs.revision }}\n", commit), [])
        good = ('[gui_forms]\nrepository = "malkuth-software/gui_forms"\nmajor = 1\nminimum = "1.0.6"\n'
                'minimum_revision = "' + commit + '"\nchannel = "main"\n'
                'platforms = ["linux-x64", "linux-arm64", "macos-arm64", "windows-x64"]\n')
        self.assertEqual(devkit_pin_errors(good), [])
        for broken in (good.replace('"1.0.6"', '"2.0.0"'), good.replace('"1.0.6"', '"1.0"'),
                       good.replace(commit, commit[:12]), good.replace("major = 1", 'major = "1"'),
                       good.replace('"main"', '"nightly"'), good.replace(', "windows-x64"', ""),
                       good.replace("malkuth-software/gui_forms", "someone/gui_forms"),
                       good.replace("[gui_forms]", "[gui-forms]"), "[gui_forms\n"):
            with self.subTest(broken=broken):
                self.assertNotEqual(devkit_pin_errors(broken), [])
        with tempfile.TemporaryDirectory() as folder:
            bad = Path(folder) / "x.lock"
            bad.write_text('repository = "o/r"\ncommit = "PIN_ME"\n', encoding="utf-8")
            with self.assertRaises(ValueError):
                lock(bad)


if __name__ == "__main__":
    unittest.main()
