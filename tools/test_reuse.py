#!/usr/bin/env python3
"""Skips the tests whose inputs have not changed since they last passed.

Every test gets a key: the platform and build profile, its command line and
properties (with machine paths taken out), the compiler, and the git tree hashes of
the source it depends on. A tree hash changes exactly when something under that
folder changes, so the key changes exactly when the test could behave differently.

What a test depends on, from where CTest says it was declared:
- a game's test (declared in games/<id>/, or named <id>_... by the shell's harness):
  that game's folder, the engines its GAME.json lists and any shared/<name> its
  build files name, and the common inputs;
- an engine's test (declared in shared/<name>/): that engine and the common inputs;
- anything else is the shell's: everything (all games, all of shared/).
The common inputs are the build (CMakeLists.txt, cmake/), the shell (src/), the test
sources (tests/), the new-game kit, the assets and the tools that pin and prepare them.

  fetch   gathers this profile's results: the newest release's, merged with those of
          this workflow's last run for the same pull request (on main, the pull
          request just merged), so neither a re-push nor the merge repeats a test.
  same-tree  on a push to main: whether the merged pull request's last successful run
          of this workflow tested exactly this tree (then the workflow has nothing to do).
  plan    reads the last results, writes the CTest exclusion for the tests that
          passed with the same key, and the keys of this run. Tests labelled `design`
          (deterministic game mechanics) are not CI's: CTest runs with -LE design.
  record  adds this run's passing tests to the results (failed tests are dropped).
  collect gathers every profile's results for a release: this commit's own, or the
          previous release's where a workflow has not finished for this commit.

Results are small JSON files named test-results-<app|core>-<platform>.json that every
release carries beside its packages, so they never expire. Anything unexpected (no
git, no CTest listing, no release) means running every test.
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import xml.etree.ElementTree as ElementTree
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
COMMON = ["CMakeLists.txt", "cmake", "src", "tests", "new-games/kit", "assets",
          "tools/game_catalog.py", "tools/package_common.py", "tools/prepare_portable_assets.py",
          "tools/test_reuse.py"]
SCHEMA = 1


TREES: dict[str, str] = {}


def tree(path: str) -> str:
    if path in TREES:
        return TREES[path]
    result = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "HEAD:" + path],
                            capture_output=True, text=True, check=False)
    if result.returncode == 0:
        TREES[path] = result.stdout.strip()
    elif "does not exist in" in result.stderr or "exists on disk, but not in" in result.stderr:
        TREES[path] = "absent"  # a path this commit doesn't have hashes as absent
    else:
        # Any other failure (no repository, an unsafe directory) must not look unchanged.
        raise OSError("git cannot read " + path + ": " + result.stderr.strip())
    return TREES[path]


def engine_dependencies(engine: str, seen: set[str] | None = None) -> set[str]:
    """The shared/ folders an engine builds on (its ENGINE.json "engines"), transitively."""
    seen = set() if seen is None else seen
    manifest = ROOT / "shared" / engine / "ENGINE.json"
    if engine in seen or not manifest.is_file():
        return set()
    seen.add(engine)
    found = set()
    for needed in json.loads(manifest.read_text(encoding="utf-8")).get("engines", []):
        found.add("shared/" + needed)
        found |= engine_dependencies(needed, seen)
    return found


def games() -> dict[str, list[str]]:
    """Each game's folder and the shared/ folders it depends on."""
    found: dict[str, list[str]] = {}
    for manifest in sorted((ROOT / "games").glob("*/GAME.json")):
        folder = manifest.parent
        data = json.loads(manifest.read_text(encoding="utf-8"))
        shared = {"shared/" + engine for engine in data.get("engines", [])}
        for engine in data.get("engines", []):
            shared |= engine_dependencies(engine)
        for build in ("build.cmake", "CMakeLists.txt"):
            if (folder / build).is_file():
                shared |= set(re.findall(r"shared/[A-Za-z0-9_]+", (folder / build).read_text(encoding="utf-8")))
        found[folder.name] = ["games/" + folder.name] + sorted(shared)
    return found


def compiler(build: Path) -> str:
    for record in sorted(build.glob("CMakeFiles/*/CMakeCXXCompiler.cmake")):
        text = record.read_text(encoding="utf-8", errors="replace")
        wanted = [line for line in text.splitlines()
                  if line.startswith(("set(CMAKE_CXX_COMPILER_ID ", "set(CMAKE_CXX_COMPILER_VERSION ",
                                      "set(CMAKE_CXX_COMPILER_TARGET "))]
        return "\n".join(wanted)
    return "unknown"


def listing(build: Path) -> dict:
    result = subprocess.run(["ctest", "--test-dir", str(build), "--show-only=json-v1"],
                            capture_output=True, text=True, check=True)
    return json.loads(result.stdout)


def design(test: dict) -> bool:
    # Deterministic game mechanics, run at design time (ctest -L design), and timing tests,
    # which keep their own proofs (tools/timing_proof.py): CI's reuse leaves both out.
    for item in test.get("properties", []):
        if item.get("name") == "LABELS" and {"design", "timing"} & set(item.get("value", [])):
            return True
    return False


def portable(value: str, build: Path) -> str:
    # Machine paths differ between runners and runs; the key is about what is run.
    text = value.replace("\\", "/")
    for prefix, name in ((build.resolve().as_posix(), "<build>"), (ROOT.as_posix(), "<source>")):
        text = text.replace(prefix, name)
    return text


def owner(test: dict, graph: dict, known: dict[str, list[str]]) -> tuple[str, list[str]]:
    declared = ""
    if "backtrace" in test:
        node = graph["nodes"][test["backtrace"]]
        declared = Path(graph["files"][node["file"]]).resolve().as_posix()
    relative = declared[len(ROOT.as_posix()) + 1:] if declared.startswith(ROOT.as_posix() + "/") else ""
    parts = relative.split("/")
    if len(parts) > 1 and parts[0] == "games" and parts[1] in known:
        return "game:" + parts[1], known[parts[1]]
    if len(parts) > 1 and parts[0] == "shared":
        return "engine:" + parts[1], ["shared/" + parts[1]] + sorted(engine_dependencies(parts[1]))
    # The shell's harness runs some tests per game (<id>_native_frames, <id>_view_contract).
    for game in sorted(known, key=len, reverse=True):
        if test["name"].startswith(game + "_"):
            return "game:" + game, known[game]
    return "shell", ["games", "shared"]


def plan(args: argparse.Namespace) -> None:
    build = Path(args.build)
    keys_path = build / "test-reuse-keys.json"
    exclude_path = Path(args.exclude)
    exclude_path.parent.mkdir(parents=True, exist_ok=True)
    exclude_path.write_text("", encoding="utf-8")
    keys_path.write_text("{}", encoding="utf-8")
    try:
        data = listing(build)
        known = games()
        common = {path: tree(path) for path in COMMON}
        toolchain = compiler(build)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print("Test reuse unavailable (" + str(error) + "); every test runs", flush=True)
        return
    results = {}
    if Path(args.results).is_file():
        try:
            stored = json.loads(Path(args.results).read_text(encoding="utf-8"))
            if stored.get("schema") == SCHEMA and stored.get("profile") == args.profile:
                results = stored.get("passed", {})
        except ValueError:
            pass
    keys = {}
    reused = []
    groups: dict[str, list[str]] = {}
    for test in data.get("tests", []):
        if design(test):
            continue
        group, folders = owner(test, data["backtraceGraph"], known)
        material = {
            "schema": SCHEMA, "profile": args.profile, "name": test["name"],
            "command": [portable(part, build) for part in test.get("command", [])],
            "properties": portable(json.dumps(test.get("properties", []), sort_keys=True), build),
            "compiler": toolchain, "common": common,
                    "folders": {folder: tree(folder) for folder in folders},
        }
        key = hashlib.sha256(json.dumps(material, sort_keys=True).encode("utf-8")).hexdigest()
        keys[test["name"]] = key
        groups.setdefault(group, []).append(test["name"])
        if results.get(test["name"]) == key:
            reused.append(test["name"])
    keys_path.write_text(json.dumps(keys, indent=1, sort_keys=True), encoding="utf-8")
    if reused:
        exclude_path.write_text("^(" + "|".join(re.escape(name) for name in sorted(reused)) + ")$", encoding="utf-8")
    running = len(keys) - len(reused)
    print("Tests: " + str(running) + " to run, " + str(len(reused)) + " reused (unchanged since they passed)", flush=True)
    for group in sorted(groups):
        names = groups[group]
        fresh = [name for name in names if name not in reused]
        print("  " + group + ": " + (str(len(fresh)) + " run" if fresh else "reused"), flush=True)


def record(args: argparse.Namespace) -> None:
    build = Path(args.build)
    keys_path = build / "test-reuse-keys.json"
    keys = json.loads(keys_path.read_text(encoding="utf-8")) if keys_path.is_file() else {}
    results_path = Path(args.results)
    passed = {}
    if results_path.is_file():
        try:
            stored = json.loads(results_path.read_text(encoding="utf-8"))
            if stored.get("schema") == SCHEMA and stored.get("profile") == args.profile:
                passed = stored.get("passed", {})
        except ValueError:
            pass
    # Keep what is still current; a renamed or changed test's old entry is dropped.
    passed = {name: key for name, key in passed.items() if keys.get(name) == key}
    fresh = 0
    for junit in args.junit:
        path = Path(junit)
        if not path.is_file():
            continue
        for case in ElementTree.parse(path).getroot().iter("testcase"):
            name = case.get("name", "")
            ok = case.get("status", "run") in ("run", "passed") and case.find("failure") is None \
                and case.find("error") is None and case.find("skipped") is None
            if ok and name in keys:
                passed[name] = keys[name]
                fresh += 1
            elif name in passed:
                del passed[name]
    results_path.parent.mkdir(parents=True, exist_ok=True)
    results_path.write_text(json.dumps({"schema": SCHEMA, "profile": args.profile, "passed": passed},
                                       indent=1, sort_keys=True), encoding="utf-8")
    print("Recorded " + str(fresh) + " passing tests; " + str(len(passed)) + " known good", flush=True)


REPOSITORY = os.environ.get("GITHUB_REPOSITORY", "falseywinchnet/games")
RESULTS = re.compile(r"test-results-(app|core)-[a-z0-9-]+\.json")


def gh(*arguments: str) -> str:
    return subprocess.run(["gh", *arguments], capture_output=True, text=True, check=True).stdout


def newest_release_with(name: str) -> str | None:
    releases = json.loads(gh("api", "repos/" + REPOSITORY + "/releases?per_page=20"))
    for release in releases:
        if release.get("draft"):
            continue
        for asset in release.get("assets", []):
            if asset.get("name") == name:
                return release["tag_name"]
    return None


def workflow_file() -> str:
    # owner/repo/.github/workflows/applications.yml@refs/heads/main
    return os.environ.get("GITHUB_WORKFLOW_REF", "").split("@")[0].rsplit("/", 1)[-1]


def pull_request_branch() -> str | None:
    """The pull request this run belongs to: its own, or on main the one just merged."""
    event = os.environ.get("GITHUB_EVENT_NAME", "")
    if event == "pull_request":
        return os.environ.get("GITHUB_HEAD_REF") or None
    if event == "push":
        pulls = json.loads(gh("api", "repos/" + REPOSITORY + "/commits/" + os.environ["GITHUB_SHA"] + "/pulls"))
        for pull in pulls:
            if pull.get("merged_at"):
                return pull["head"]["ref"]
    return None


def latest_run(workflow: str, branch: str, successful: bool = False) -> dict | None:
    runs = json.loads(gh("api", "repos/" + REPOSITORY + "/actions/workflows/" + workflow +
                         "/runs?event=pull_request&per_page=20&branch=" + branch)).get("workflow_runs", [])
    current = os.environ.get("GITHUB_RUN_ID", "")
    for run in runs:
        if str(run.get("id")) == current or run.get("status") != "completed":
            continue
        if successful and run.get("conclusion") != "success":
            continue
        return run
    return None


def tree_of(sha: str) -> str:
    return gh("api", "repos/" + REPOSITORY + "/commits/" + sha, "--jq", ".commit.tree.sha").strip()


def load_passed(path: Path) -> dict:
    try:
        stored = json.loads(path.read_text(encoding="utf-8"))
        return stored.get("passed", {}) if stored.get("schema") == SCHEMA else {}
    except (OSError, ValueError):
        return {}


def run_artifact(run_id: int, name: str, directory: Path) -> Path | None:
    """The results file a run uploaded as the artifact `name`, or None."""
    directory.mkdir(parents=True, exist_ok=True)
    result = subprocess.run(["gh", "run", "download", str(run_id), "--repo", REPOSITORY, "-n", name,
                             "-D", str(directory)], capture_output=True, text=True, check=False)
    found = sorted(directory.rglob("test-results-*.json"))
    return found[0] if result.returncode == 0 and found else None


def fetch(args: argparse.Namespace) -> None:
    target = Path(args.results)
    target.parent.mkdir(parents=True, exist_ok=True)
    try:
        tag = newest_release_with(target.name)
        if tag is not None:
            gh("release", "download", tag, "--repo", REPOSITORY, "--pattern", target.name,
               "--dir", str(target.parent), "--clobber")
            print("Test results from " + tag, flush=True)
        else:
            print("No release carries " + target.name + " yet", flush=True)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print("Could not fetch " + target.name + " from a release (" + str(error).strip() + ")", flush=True)
    try:
        branch = pull_request_branch()
        run = latest_run(workflow_file(), branch) if branch else None
        if run is not None:
            found = run_artifact(run["id"], target.stem, target.parent / ("run-" + str(run["id"])))
            if found is not None:
                passed = load_passed(target) if target.is_file() else {}
                passed.update(load_passed(found))  # the pull request's are the newer
                profile = json.loads(found.read_text(encoding="utf-8")).get("profile")
                target.write_text(json.dumps({"schema": SCHEMA, "profile": profile, "passed": passed},
                                             indent=1, sort_keys=True), encoding="utf-8")
                print("Merged results from run " + str(run["id"]) + " of " + branch, flush=True)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        print("No pull request results merged (" + str(error).strip() + ")", flush=True)


def same_tree(args: argparse.Namespace) -> None:
    skip = False
    try:
        if os.environ.get("GITHUB_EVENT_NAME") == "push":
            branch = pull_request_branch()
            run = latest_run(args.workflow or workflow_file(), branch, successful=True) if branch else None
            if run is not None and tree_of(run["head_sha"]) == tree_of(os.environ["GITHUB_SHA"]):
                skip = True
                print("Run " + str(run["id"]) + " of " + branch + " passed on this exact tree; nothing to do", flush=True)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        print("Cannot compare with the pull request (" + str(error).strip() + "); running", flush=True)
    if "GITHUB_OUTPUT" in os.environ:
        with Path(os.environ["GITHUB_OUTPUT"]).open("a", encoding="utf-8") as stream:
            stream.write("skip=" + ("true" if skip else "false") + "\n")
    if not skip:
        print("Running", flush=True)


def collect(args: argparse.Namespace) -> None:
    """Fill the folder with every profile's results: fresh ones are already there."""
    folder = Path(args.results)
    folder.mkdir(parents=True, exist_ok=True)
    # Results of another workflow (game-core checks run only on pull requests): from the
    # merged pull request's last run of it.
    try:
        branch = pull_request_branch() if args.workflow else None
        run = latest_run(args.workflow, branch) if branch else None
        if run is not None:
            for name in args.expect:
                if not (folder / name).is_file():
                    found = run_artifact(run["id"], Path(name).stem, folder / ("run-" + Path(name).stem))
                    if found is not None:
                        (folder / name).write_bytes(found.read_bytes())
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        print("  no results from " + str(args.workflow) + " (" + str(error).strip() + ")", flush=True)
    for name in args.expect:
        if (folder / name).is_file():
            print("  " + name + ": this commit's", flush=True)
            continue
        try:
            tag = newest_release_with(name)
            if tag is not None:
                gh("release", "download", tag, "--repo", REPOSITORY, "--pattern", name, "--dir", str(folder), "--clobber")
                print("  " + name + ": carried from " + tag, flush=True)
                continue
        except (OSError, ValueError, subprocess.CalledProcessError):
            pass
        print("  " + name + ": none yet", flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=("fetch", "plan", "record", "collect", "same-tree"))
    parser.add_argument("--build", help="the CTest build directory")
    parser.add_argument("--profile", help="platform and build profile, e.g. app-macos-arm64")
    parser.add_argument("--results", help="the results file (collect: the folder)")
    parser.add_argument("--workflow", help="collect, same-tree: the workflow file whose pull request run to use")
    parser.add_argument("--expect", nargs="*", default=[], help="collect: the results files a release carries")
    parser.add_argument("--exclude", default="test-reuse-exclude.txt", help="plan: where the CTest -E pattern goes")
    parser.add_argument("--junit", nargs="*", default=[], help="record: CTest JUnit reports of this run")
    args = parser.parse_args()
    if args.command == "same-tree":
        same_tree(args)
    elif args.command == "fetch":
        fetch(args)
    elif args.command == "collect":
        collect(args)
    elif args.command == "plan":
        try:
            plan(args)
        except Exception as error:  # noqa: BLE001 - planning must never fail a job
            print("Test reuse unavailable (" + type(error).__name__ + ": " + str(error) + "); every test runs", flush=True)
            Path(args.exclude).parent.mkdir(parents=True, exist_ok=True)
            Path(args.exclude).write_text("", encoding="utf-8")
    else:
        record(args)


if __name__ == "__main__":
    sys.exit(main())
