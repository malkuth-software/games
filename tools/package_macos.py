"""Bundle native Mach-O dependencies and produce an ad-hoc-signed app and installer."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import stat
import subprocess
from package_common import (BUNDLE_IDENTIFIER, ROOT, copy_resources, project_version,
                            write_manifest)

# The pinned harness (harness.lock) at template_harness/ in the workspace: its audit of
# every image's architecture, minimum macOS and C++ runtime.
# The in-house build (tools/build_in_house.py) names the harness it runs from.
HARNESS = Path(os.environ.get("HARNESS_TAPEOUT_TOOLS") or ROOT / "template_harness" / "harness")


def run(arguments):
    return subprocess.check_output(arguments, text=True).strip()


def rpaths(path):
    return re.findall(r"cmd LC_RPATH\n\s+cmdsize \d+\n\s+path (.*?) \(offset", run(["otool", "-l", str(path)]))


def dependencies(path):
    return [line.strip().split(" (", 1)[0] for line in run(["otool", "-L", str(path)]).splitlines()[1:]]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", type=Path, required=True)
    # An installed GUI.Forms SDK prefix (cmake --install or tools/build_sdk.py): its notices in
    # share/licenses/GUIForms and its fonts in share/GUIForms/fonts.
    parser.add_argument("--toolkit", type=Path, required=True, help="installed GUI.Forms SDK prefix")
    # The packaged source commit; this checkout's HEAD through git when omitted.
    parser.add_argument("--source-revision", help="source commit recorded in package-manifest.json")
    # GUI.Forms' LLVM 23 runtime built for macOS 14 (GUI_FORMS_LLVM_RUNTIME), whose
    # libc++, libc++abi and libunwind ship inside the app.
    parser.add_argument("--runtime", type=Path, required=True)
    parser.add_argument("--output", type=Path, default=Path("dist"))
    args = parser.parse_args()
    # template_harness marks a build that is only tried out (harness/tapeout_app.py --trial).
    for folder in (args.build, args.build.parent):
        if (folder / "TRIAL").is_file():
            raise SystemExit((folder / "TRIAL").read_text(encoding="utf-8"))
    build = args.build.resolve()
    source_app = build / "games.app"
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    app = output / "PlaySuite.app"
    shutil.copytree(source_app, app)
    # The build copied the SDK's fonts and notices into the bundle with their modes; an SDK
    # installed read-only (0444) leaves them unwritable, and copy_resources rewrites them.
    for copied in app.rglob("*"):
        if copied.is_file() and not copied.is_symlink():
            copied.chmod(copied.stat().st_mode | stat.S_IWUSR)
    executable = app / "Contents/MacOS/games"
    original_executable = source_app / "Contents/MacOS/games"
    frameworks = app / "Contents/Frameworks"
    frameworks.mkdir(exist_ok=True)
    resources = app / "Contents/Resources"
    copy_resources(build, args.toolkit, resources)
    runtime = args.runtime.resolve()
    built = json.loads((runtime / "runtime-manifest.json").read_text(encoding="utf-8"))
    if built.get("llvm_version") != "23.1.7" or built.get("deployment_target") != "14.0":
        raise RuntimeError("Review the runtime and its license notices before packaging another LLVM runtime")
    shutil.copytree(runtime / "share/licenses/llvm-runtimes", resources / "licenses/LLVM")
    plist_path = app / "Contents/Info.plist"
    plist = plistlib.loads(plist_path.read_bytes())
    plist["LSMinimumSystemVersion"] = "14.0"
    plist["CFBundleDisplayName"] = "PlaySuite"
    if plist.get("CFBundleIdentifier") != BUNDLE_IDENTIFIER:
        raise RuntimeError("The bundle identifier is not " + BUNDLE_IDENTIFIER + " (cmake/Application.cmake)")
    plist_path.write_bytes(plistlib.dumps(plist))

    def expand(value, owner):
        return Path(value.replace("@loader_path", str(owner.parent)).replace("@executable_path", str(original_executable.parent)))

    def resolve(value, owner):
        if value.startswith("@rpath/"):
            relative = value[len("@rpath/"):]
            candidates = [expand(base, owner) / relative for base in rpaths(owner)]
            candidates += [expand(base, original_executable) / relative for base in rpaths(original_executable)]
        else:
            candidates = [expand(value, owner)]
        for candidate in candidates:
            if candidate.is_absolute() and candidate.is_file():
                return candidate.resolve()
        raise RuntimeError("Unresolved dependency " + value + " in " + str(owner))

    pending = [(original_executable, executable)]
    seen = set()
    origins = {}
    while pending:
        original, target = pending.pop(0)
        if target in seen:
            continue
        seen.add(target)
        identifiers = run(["otool", "-D", str(original)]).splitlines()[1:]
        own_id = identifiers[0] if identifiers else None
        for dependency in dependencies(original):
            if dependency == own_id or dependency.startswith(("/System/", "/usr/lib/")):
                continue
            source = resolve(dependency, original)
            name = Path(dependency).name
            destination = frameworks / name
            digest = hashlib.sha256(source.read_bytes()).hexdigest()
            if name in origins and origins[name] != digest:
                raise RuntimeError("Dependency basename collision: " + name)
            if name not in origins:
                shutil.copy2(source, destination)
                destination.chmod(0o755)
                run(["install_name_tool", "-id", "@rpath/" + name, str(destination)])
                origins[name] = digest
                pending.append((source, destination))
            # @rpath references stay (GUI.Forms' runtime contract); the image's own
            # rpath below points them into Frameworks. Absolute ones are rewritten.
            if not dependency.startswith("@rpath/"):
                prefix = "@executable_path/../Frameworks/" if target == executable else "@loader_path/"
                run(["install_name_tool", "-change", dependency, prefix + name, str(target)])
        bundled = "@executable_path/../Frameworks" if target == executable else "@loader_path"
        present = rpaths(target)
        for path in present:
            if not path.startswith("@"):
                run(["install_name_tool", "-delete_rpath", path, str(target)])
        if bundled not in present:
            run(["install_name_tool", "-add_rpath", bundled, str(target)])
    # CMake also copies the real versioned filename; remove only redundant
    # copies that are not members of the resolved dependency closure.
    for library in frameworks.iterdir():
        if library not in seen:
            library.unlink()
    for target in seen:
        identifiers = run(["otool", "-D", str(target)]).splitlines()[1:]
        own_id = identifiers[0] if identifiers else None
        for dependency in dependencies(target):
            if dependency == own_id or dependency.startswith(("/System/", "/usr/lib/")):
                continue
            if not dependency.startswith(("@rpath/", "@loader_path/", "@executable_path/../Frameworks/")):
                raise RuntimeError("Nonportable dependency: " + dependency)
            if not (frameworks / Path(dependency).name).is_file():
                raise RuntimeError("Missing bundled dependency: " + dependency)
        run(["strip", "-S", "-x", str(target)])
        run(["codesign", "--force", "--sign", "-", str(target)])
    # Every image is arm64, at most macOS 14.0, with no system or absolute libc++.
    run(["python3", str(HARNESS / "audit_macos_minimum.py"), str(app)])
    write_manifest(resources, "macOS", "arm64", args.source_revision)
    run(["codesign", "--force", "--deep", "--sign", "-", str(app)])
    run(["codesign", "--verify", "--deep", "--strict", str(app)])
    stem = "playsuite-" + project_version() + "-macos-arm64"
    run(["ditto", "-c", "-k", "--keepParent", str(app), str(output / (stem + ".zip"))])
    installer_root = output / "installer-root"
    shutil.copytree(app, installer_root / "PlaySuite.app")
    components = output / "components.plist"
    run(["pkgbuild", "--analyze", "--root", str(installer_root), str(components)])
    records = plistlib.loads(components.read_bytes())
    for record in records:
        record["BundleIsRelocatable"] = False
    components.write_bytes(plistlib.dumps(records))
    run(["pkgbuild", "--root", str(installer_root), "--component-plist", str(components),
         "--install-location", "/Applications",
         "--identifier", BUNDLE_IDENTIFIER, "--version", project_version(), str(output / (stem + ".pkg"))])


if __name__ == "__main__":
    main()
