#!/usr/bin/env python3
"""Restores what GUI.Forms published for the pinned revision.

GUI.Forms' CI publishes one archive per platform from each tested main build, as
the prerelease build-<revision>. This downloads the archive for this platform,
checks it against the digest recorded here and the revision in its manifest, and
unpacks its compiler cache (.ccache) and, on macOS, the LLVM 23 runtime built for
macOS 14 (.build/toolchain). A missing or mismatched cache only means compiling
from source. The macOS runtime is then verified against this machine's compiler
and SDK, and rebuilt from GUI.Forms' pinned LLVM source when it does not match.
"""
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tarfile
from pathlib import Path

from package_common import TOOLKIT_REVISION

# SHA-256 of each archive in release build-<TOOLKIT_REVISION> (GitHub's asset
# digests of build-9eac1f3).
DIGESTS: dict[str, str] = {
    "linux-x64": "7e7defa1c07ebfdb91718085d420f0f2fc6f0094fb9bc0973ec74e9f3e4df696",
    "linux-arm64": "2b6373c270d83123a142cf4593d0f7826c296cc98e21b1d45b1e790eb950070f",
    "macos-arm64": "5454249b484096c3905bcfb3095a6cd9afd48e9743f22d062fb02b080e3d427f",
    "windows-x64": "3092e272a764ba427cda49d501b1a6da0b3cf025a943d1c0f4a87f1e7a34ab7a",
}
RUNTIME = Path(".build/toolchain/llvm-23.1.7-macos14")


def wanted(name: str) -> bool:
    for root in (".ccache", ".build/toolchain"):
        if name == root or name.startswith(root + "/"):
            return True
    return name == "cache-manifest.json"


def restore(platform: str) -> str:
    # PlaySuite's platform names are GUI.Forms' (and the harness's).
    name = platform
    if name not in DIGESTS:
        return "no GUI.Forms cache is published for " + platform
    archive = Path("gui-forms-cache-" + name + ".tar.gz")
    tag = "build-" + TOOLKIT_REVISION
    result = subprocess.run(["gh", "release", "download", tag, "--repo", "malkuth-software/gui_forms",
                             "--pattern", archive.name, "--clobber"], check=False)
    if result.returncode != 0 or not archive.exists():
        return "release " + tag + " has no " + archive.name
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    if DIGESTS.get(name) != digest:
        return archive.name + " digest " + digest + " is not the recorded " + str(DIGESTS.get(name))
    with tarfile.open(archive) as bundle:
        members = []
        for member in bundle.getmembers():
            if not wanted(member.name):
                continue
            if member.islnk() or ".." in Path(member.name).parts or Path(member.name).is_absolute():
                return archive.name + " holds an unsafe entry " + member.name
            # The runtime's dylib version links stay inside lib/.
            if member.issym() and ("/" in member.linkname or member.linkname.startswith(".")):
                return archive.name + " holds an unsafe link " + member.name
            members.append(member)
        bundle.extractall(".", members=members)
    archive.unlink()
    manifest = json.loads(Path("cache-manifest.json").read_text(encoding="utf-8"))
    if manifest.get("revision") != TOOLKIT_REVISION:
        return "manifest revision " + str(manifest.get("revision")) + " is not the pin"
    return "restored " + name + " for " + TOOLKIT_REVISION[:7]


def prepare_runtime() -> None:
    # The macOS runtime tools are the pinned harness's (harness.lock), checked out at
    # template_harness/ in the workspace.
    tools = Path("template_harness/harness")
    check = subprocess.run([sys.executable, str(tools / "macos_runtime_manifest.py"), str(RUNTIME)], check=False)
    if check.returncode != 0:
        print("Building the LLVM 23 runtime for macOS 14 from GUI.Forms' pinned source", flush=True)
        shutil.rmtree(RUNTIME, ignore_errors=True)
        work = Path(os.environ.get("RUNNER_TEMP", ".build")) / "llvm-runtimes"
        subprocess.run([sys.executable, str(tools / "build_macos_runtimes.py"), "--work", str(work),
                        "--prefix", str(RUNTIME.resolve()), "--jobs", "4"], check=True)
        subprocess.run([sys.executable, str(tools / "macos_runtime_manifest.py"), str(RUNTIME)], check=True)
    subprocess.run([sys.executable, str(tools / "audit_macos_minimum.py"), str(RUNTIME / "lib")], check=True)


def main() -> None:
    platform = sys.argv[1]
    print("GUI.Forms cache: " + restore(platform), flush=True)
    if platform == "macos-arm64" and sys.platform.startswith("linux"):
        # macOS is built on the Linux build host (owner ruling, 2026-12-23): its runtime is STXlib's
        # declaration-built one (gui_forms .github/actions/macos-cross), never the Mac-built one.
        shutil.rmtree(RUNTIME, ignore_errors=True)
        print("macOS on the build host: the cross build prepares the declaration-built runtime", flush=True)
    elif platform == "macos-arm64":
        prepare_runtime()


if __name__ == "__main__":
    main()
