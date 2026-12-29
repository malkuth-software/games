#!/usr/bin/env python3
"""Timing tests run only for code whose timing has not been proven: a new game, or a changed compile.

    python3 tools/timing_proof.py digest --root R --inputs PATH...
    python3 tools/timing_proof.py gate   --root R --test NAME --unit DIR --inputs PATH... -- COMMAND...
    python3 tools/timing_proof.py record --root R --test NAME --unit DIR --inputs PATH...

A timing test (CTest label `timing`, cmake/TimingProof.cmake's
games_timing_test) checks wall time or cost: how long a garden takes to grow,
what a minute of music costs, how far apart a deal's frames fall. Its result
depends only on the compiled code it measures, so once it has passed for that
code it is not run again. The proof is <unit>/timing_proof.json, one entry per
test: the digest of its inputs, the inputs, and the date it passed.

The inputs are what decides the compiled code: the unit's folder and the
other folders and files the test names (every file in them but the proofs),
plus devkit.toml (the GUI.Forms pin's floors), harness.lock (the devkit
harness and through it the pinned compiler) and the GUI.Forms commit the
build linked: the revision of .ci/gui_forms-resolved.json (the devkit
harness's resolved record; through GUI.Forms' stx.lock it names the STXlib
commit too), which moves while devkit.toml stays. The digest is SHA-256 over
each file's path relative to the root and its bytes with CRLF read as LF, then
that revision; with no record (GUI.Forms not resolved) there is no digest.

gate compares the current digest with the recorded one. Equal: it prints the
proof and exits 77, which the test reports as skipped. Different, or no proof
(a new game): it runs the command, and on a pass prints the record command,
which the integrator runs when folding the change and commits the proof with
it; a pass never writes the proof by itself. GAMES_TIMING_FORCE=1 runs the
command whatever the proof says.
"""
from __future__ import annotations
import argparse
import datetime
import hashlib
import json
import os
import re
from pathlib import Path
import shlex
import subprocess
import sys

SKIP: int = 77
PROOF_NAME: str = "timing_proof.json"
PINS: tuple[str, ...] = ("devkit.toml", "harness.lock")
RESOLVED_RECORD: str = ".ci/gui_forms-resolved.json"
FULL_COMMIT = re.compile(r"[0-9a-f]{40}")


def linked_revision(root: Path) -> str:
    """The GUI.Forms commit whose SDK the build linked, from the resolved record."""
    path: Path = root / RESOLVED_RECORD
    if not path.is_file():
        raise SystemExit("timing_proof: no " + RESOLVED_RECORD + " under " + str(root)
                         + ": resolve GUI.Forms first (the devkit harness's resolve_gui_forms.py resolve)")
    record = json.loads(path.read_text(encoding="utf-8"))
    revision = record.get("revision") if isinstance(record, dict) else None
    if not isinstance(revision, str) or FULL_COMMIT.fullmatch(revision) is None:
        raise SystemExit("timing_proof: " + str(path) + " names no full GUI.Forms commit (revision)")
    return revision


def input_files(root: Path, inputs: list[str]) -> list[Path]:
    """Every file the inputs name: a named file, and each file under a named folder but proofs and caches."""
    found: set[Path] = set()
    name: str
    for name in [*inputs, *PINS]:
        path: Path = root / name
        if path.is_file():
            found.add(path)
        elif path.is_dir():
            found.update(file for file in path.rglob("*")
                         if file.is_file() and file.name != PROOF_NAME and "__pycache__" not in file.parts
                         and not any(part.startswith(".") for part in file.relative_to(root).parts))
        else:
            raise SystemExit("timing_proof: input " + name + " does not exist under " + str(root))
    return sorted(found, key=lambda file: file.relative_to(root).as_posix())


def digest(root: Path, inputs: list[str]) -> str:
    total = hashlib.sha256()
    path: Path
    for path in input_files(root, inputs):
        total.update(path.relative_to(root).as_posix().encode("utf-8") + b"\0")
        total.update(hashlib.sha256(path.read_bytes().replace(b"\r\n", b"\n")).digest())
    total.update(b"gui_forms\0" + linked_revision(root).encode("ascii"))
    return total.hexdigest()


def read_proof(root: Path, unit: str) -> dict:
    path: Path = root / unit / PROOF_NAME
    if not path.is_file():
        return {"tests": {}}
    proof: dict = json.loads(path.read_text(encoding="utf-8"))
    proof.setdefault("tests", {})
    return proof


def record_command(root: Path, test: str, unit: str, inputs: list[str]) -> str:
    words: list[str] = ["python3", "-B", "tools/timing_proof.py", "record", "--root", ".", "--test", test,
                        "--unit", unit, "--inputs", *inputs]
    return " ".join(shlex.quote(word) for word in words)


def record(root: Path, test: str, unit: str, inputs: list[str], today: str | None = None) -> dict:
    """Writes the proof that `test` passed on the current inputs today."""
    proof: dict = read_proof(root, unit)
    entry: dict = {"digest": digest(root, inputs), "inputs": sorted(set(inputs) | set(PINS)),
                   "proven": today or datetime.date.today().isoformat()}
    proof["tests"][test] = entry
    proof["tests"] = dict(sorted(proof["tests"].items()))
    (root / unit / PROOF_NAME).write_text(json.dumps(proof, indent=2) + "\n", encoding="utf-8")
    return entry


def gate(root: Path, test: str, unit: str, inputs: list[str], command: list[str]) -> int:
    current: str = digest(root, inputs)
    entry: dict | None = read_proof(root, unit)["tests"].get(test)
    if entry is not None and entry.get("digest") == current and os.environ.get("GAMES_TIMING_FORCE") != "1":
        print(test + ": timing proven on " + str(entry.get("proven")) + " for these inputs (digest " + current[:12]
              + "); skipped. GAMES_TIMING_FORCE=1 runs it.", flush=True)
        return SKIP
    if entry is None:
        print(test + ": no timing proof in " + unit + "/" + PROOF_NAME + "; running.", flush=True)
    else:
        print(test + ": inputs changed since the proof of " + str(entry.get("proven")) + " (digest "
              + str(entry.get("digest"))[:12] + ", now " + current[:12] + "); running.", flush=True)
    status: int = subprocess.run(command, check=False).returncode
    if status == 0:
        print(test + ": passed. Record the proof with the change:\n  " + record_command(root, test, unit, inputs),
              flush=True)
    return status


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("action", choices=("digest", "gate", "record"))
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--test", default="")
    parser.add_argument("--unit", default="")
    parser.add_argument("--inputs", nargs="+", required=True)
    words: list[str] = sys.argv[1:]
    command: list[str] = words[words.index("--") + 1:] if "--" in words else []
    arguments = parser.parse_args(words[:words.index("--")] if "--" in words else words)
    root: Path = arguments.root.resolve()
    if arguments.action == "digest":
        print(digest(root, arguments.inputs))
        return 0
    if not arguments.test or not arguments.unit:
        parser.error(arguments.action + " needs --test and --unit")
    if arguments.action == "record":
        entry: dict = record(root, arguments.test, arguments.unit, arguments.inputs)
        print(arguments.test + ": proof recorded in " + arguments.unit + "/" + PROOF_NAME + " (" + entry["digest"][:12] + ")")
        return 0
    if not command:
        parser.error("gate needs the test command after --")
    return gate(root, arguments.test, arguments.unit, arguments.inputs, command)


if __name__ == "__main__":
    sys.exit(main())
