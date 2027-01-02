#!/usr/bin/env python3
"""Design tests (ctest -L design: the deterministic game mechanics) never assert on wall time.

A design test may time what it runs and print it, but no check may read the
measurement: a loaded machine (parallel ctest, a shared runner) stretches wall
time, so such a check fails with the rules intact. A cost bound belongs in a
deterministic measure (tries, nodes, sizes) or in a timing test (label
`timing`, cmake/TimingProof.cmake), which runs only while its code is unproven.

The scan reads the test registrations (CMakeLists.txt and games/*/build.cmake:
add_executable, add_test, set_tests_properties ... LABELS design), then each
labelled program's test sources: a name assigned from a clock or a duration
(steady_clock, system_clock, high_resolution_clock, FrameClock, duration<,
duration_cast<), or from such a name, is a measurement; a check (CHECK,
REQUIRE, EXPECT_*, assert, require, check) whose arguments name one, string
literals aside, is a finding. Names are matched file-wide, so a measurement
should not share its name with another variable of the file.
"""
from __future__ import annotations
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]
COMMAND = re.compile(r"\b(add_executable|add_test|set_tests_properties)\s*\(([^)]*)\)", re.DOTALL)
CLOCK = re.compile(r"\b(steady_clock|system_clock|high_resolution_clock|FrameClock)\b|\bduration(?:_cast)?\s*<")
ASSIGNMENT = re.compile(r"\b([A-Za-z_]\w*)\s*(?:\+|-|\*)?=(?!=)\s*([^;]*);")
CHECK_CALL = re.compile(r"\b(CHECK|REQUIRE|EXPECT_\w+|assert|require|check)\s*\(")
# String and character literals (emptied) and comments (dropped), in one pass so a
# "//" inside a string is not taken for a comment.
LITERAL_OR_COMMENT = re.compile(r'"(?:\\.|[^"\\\n])*"' + r"|'(?:\\.|[^'\\\n])*'|//[^\n]*|/\*.*?\*/", re.DOTALL)


def design_test_sources(root: Path) -> list[Path]:
    """The test sources of every program a `design`-labelled test runs."""
    sources: set[Path] = set()
    listings: list[Path] = [root / "CMakeLists.txt", *sorted(root.glob("games/*/build.cmake"))]
    listing: Path
    for listing in listings:
        if not listing.is_file():
            continue
        text: str = re.sub(r"#[^\n]*", "", listing.read_text(encoding="utf-8"))
        base: Path = listing.parent
        programs: dict[str, list[Path]] = {}
        tests: dict[str, str] = {}
        design: set[str] = set()
        match: re.Match[str]
        for match in COMMAND.finditer(text):
            words: list[str] = [word.strip('"') for word in match.group(2).split()]
            if not words:
                continue
            if match.group(1) == "add_executable":
                files: list[Path] = []
                word: str
                for word in words[1:]:
                    word = word.replace("${GAME_MODULE_DIR}", str(base)).replace("${CMAKE_CURRENT_SOURCE_DIR}", str(base))
                    if word.endswith((".cpp", ".mm")) and "/tests/" in "/" + word:
                        path: Path = Path(word) if Path(word).is_absolute() else base / word
                        files.append(path)
                programs[words[0]] = files
            elif match.group(1) == "add_test" and words[0] == "NAME" and len(words) > 3 and words[2] == "COMMAND":
                tests[words[1]] = words[3]
            elif match.group(1) == "set_tests_properties" and "PROPERTIES" in words:
                at: int = words.index("PROPERTIES")
                properties: list[str] = words[at + 1:]
                if "LABELS" in properties and "design" in properties[properties.index("LABELS") + 1:]:
                    design.update(words[:at])
        name: str
        for name in design:
            sources.update(path for path in programs.get(tests.get(name, ""), []) if path.is_file())
    return sorted(sources)


def arguments_at(text: str, start: int) -> str:
    """The text inside the parentheses that open at text[start - 1]."""
    depth: int = 1
    index: int = start
    while index < len(text) and depth:
        depth += {"(": 1, ")": -1}.get(text[index], 0)
        index += 1
    return text[start:index - 1]


def clock_checks(source: str) -> list[str]:
    """The checks in a C++ source whose arguments read a wall-clock measurement."""
    text: str = LITERAL_OR_COMMENT.sub(lambda match: '""' if match.group(0)[0] in "\"'" else " ", source)
    measured: set[str] = set()
    changed: bool = True
    while changed:
        changed = False
        match: re.Match[str]
        for match in ASSIGNMENT.finditer(text):
            name: str = match.group(1)
            value: str = match.group(2)
            if name in measured:
                continue
            if CLOCK.search(value) or any(re.search(r"\b" + re.escape(known) + r"\b", value) for known in measured):
                measured.add(name)
                changed = True
    found: list[str] = []
    call: re.Match[str]
    for call in CHECK_CALL.finditer(text):
        arguments: str = arguments_at(text, call.end())
        if any(re.search(r"\b" + re.escape(name) + r"\b", arguments) for name in measured):
            found.append(call.group(1) + "(" + " ".join(arguments.split()) + ")")
    return found


class ClockCheckScanner(unittest.TestCase):
    def test_finds_a_check_on_a_measurement_and_what_it_feeds(self) -> None:
        source: str = """
            const auto t0 = std::chrono::steady_clock::now();
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            worst = std::max(worst, ms);
            CHECK(worst < 5);
            require(ms < 2, "fast");
        """
        self.assertEqual(clock_checks(source), ["CHECK(worst < 5)", 'require(ms < 2, "")'])

    def test_a_printed_measurement_and_unrelated_checks_pass(self) -> None:
        source: str = """
            const auto t0 = std::chrono::steady_clock::now();
            const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            std::printf("took %.1f ms\\n", took);
            CHECK(g.ok && g.tries == 1);
            check(count == 3, "took no time");  // took
        """
        self.assertEqual(clock_checks(source), [])

    def test_reads_the_design_label_from_the_registrations(self) -> None:
        sources: list[Path] = design_test_sources(ROOT)
        self.assertIn(ROOT / "games/catchingthieves/tests/thieves_tests.cpp", sources)
        self.assertIn(ROOT / "tests/rules_tests.cpp", sources)


class DesignTestsReadNoClock(unittest.TestCase):
    def test_no_design_test_asserts_on_wall_time(self) -> None:
        findings: list[str] = []
        path: Path
        for path in design_test_sources(ROOT):
            check: str
            for check in clock_checks(path.read_text(encoding="utf-8", errors="replace")):
                findings.append(str(path.relative_to(ROOT)) + ": " + check)
        self.assertEqual(findings, [], "design tests must not assert on wall time")


if __name__ == "__main__":
    unittest.main()
