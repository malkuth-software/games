"""Shared app resources and notices, read from an installed GUI.Forms SDK prefix (--toolkit)."""
from pathlib import Path
import hashlib
import json
import os
import re
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]


# The devkit harness's record of the GUI.Forms build this workspace links
# (resolve_gui_forms.py resolve writes it beside the SDK it fetches).
RESOLVED_RECORD = Path(".ci") / "gui_forms-resolved.json"


def toolkit_revision(workspace=ROOT):
    """The GUI.Forms commit whose prebuilt SDK the build linked: the resolved record's
    revision, a full commit. devkit.toml holds only floors, so no other file names it."""
    record_path = workspace / RESOLVED_RECORD
    if not record_path.is_file():
        raise RuntimeError("no " + RESOLVED_RECORD.as_posix() + " in " + str(workspace)
                           + ": resolve GUI.Forms first (resolve_gui_forms.py resolve)")
    record = json.loads(record_path.read_text(encoding="utf-8"))
    revision = record.get("revision") if isinstance(record, dict) else None
    if not isinstance(revision, str) or re.fullmatch(r"[0-9a-f]{40}", revision) is None:
        raise RuntimeError(str(record_path) + " names no full GUI.Forms commit (revision)")
    return revision


def sdk_notices(prefix):
    """GUI.Forms' licences in an installed SDK prefix (`cmake --install` of GUI.Forms, or
    its tools/build_sdk.py): share/licenses/GUIForms, every notice for what the SDK links
    (its stx packages, stx_vorbis among them, HarfBuzz, FreeType, Skia, SheenBidi, Unicode,
    BFFT, the LLVM runtime on Linux) under the names its install gives them."""
    notices = prefix / "share/licenses/GUIForms"
    if not (notices / "LICENSE").is_file():
        raise RuntimeError(str(prefix) + " is not an installed GUI.Forms SDK prefix "
                           "(no share/licenses/GUIForms/LICENSE); pass --toolkit <prefix>")
    return notices


def sdk_fonts(prefix):
    """The SDK's bundled fonts (GUIForms_FONT_DIR): share/GUIForms/fonts."""
    fonts = prefix / "share/GUIForms/fonts"
    if not fonts.is_dir():
        raise RuntimeError(str(prefix) + " has no share/GUIForms/fonts")
    return fonts


def source_revision(given):
    """The packaged source commit: `given` (--source-revision) when set, else this checkout's
    HEAD through git; a package built from an exported tree passes it."""
    if given:
        return given
    try:
        return subprocess.check_output(["git", "-C", str(ROOT), "rev-parse", "HEAD"], text=True,
                                       stderr=subprocess.DEVNULL).strip()
    except (OSError, subprocess.CalledProcessError) as error:
        raise RuntimeError("No git checkout at " + str(ROOT) + "; pass --source-revision") from error


def missing_prepared_files(assets):
    """Every card, sound and game resource the prepared manifests list, absent from `assets`."""
    listed = []
    cards = assets / "cards/manifest.json"
    if cards.is_file():
        listed += ["cards/" + record["file"] for record in json.loads(cards.read_text(encoding="utf-8"))]
    audio = assets / "audio/portable_manifest.json"
    if audio.is_file():
        manifest = json.loads(audio.read_text(encoding="utf-8"))
        listed += ["audio/" + record["file"] for record in manifest.get("files", [])]
        listed += [record["file"] for record in manifest.get("module_resources", [])]
    return [name for name in listed if not (assets / name).is_file()]


# The vendor identity every product shares (owner, 2026-10-27), and the names 0.5.x
# installed under, which an upgrade must still find. Save folders (src/runtime_paths.cpp,
# Rainstar/Games) are user data and keep their names.
VENDOR = "Malkuth Software"
BUNDLE_IDENTIFIER = "com.malkuthsoft.playsuite"
LINUX_PACKAGE = "playsuite"  # the vendor name stays out of package names (owner, 2026-10-27)
LEGACY_LINUX_PACKAGE = "rainstar-games"
# The .deb Maintainer of every product (owner, 2026-10-27).
MAINTAINER = VENDOR + " <maintainer@malkuthsoft.com>"
# The Windows uninstall entry 0.5.x registered; upgrades rewrite the same entry.
WINDOWS_UNINSTALL_KEY = "RainstarGames"
# Where 0.5.x installed on Windows; an upgrade over it stays there.
LEGACY_WINDOWS_INSTALL = "$LOCALAPPDATA\\Rainstar\\Games"


def project_version():
    from publication_version import baseline, validate
    version = os.environ.get("GAMES_RELEASE_VERSION") or baseline(ROOT)
    validate(version)
    return version


def copy_resources(build, toolkit, destination):
    cache = (build / "CMakeCache.txt").read_text(encoding="utf-8")
    compiled_version = re.search(r"^CMAKE_PROJECT_VERSION:STATIC=(.+)$", cache, re.MULTILINE)
    if not compiled_version or compiled_version.group(1) != project_version():
        raise RuntimeError("Packaging version differs from the configured native application")
    destination.mkdir(parents=True, exist_ok=True)
    assets = build / "assets"
    if not assets.is_dir():
        assets = build / "games.app/Contents/Resources/assets"
    shutil.copytree(assets, destination / "assets", dirs_exist_ok=True)
    # A package that lost a prepared file would only show it when the game opens.
    missing = missing_prepared_files(destination / "assets")
    if missing:
        raise RuntimeError("Packaged assets are missing prepared files: " + ", ".join(missing[:10]))
    shutil.copytree(sdk_fonts(toolkit), destination / "fonts", dirs_exist_ok=True)
    notices = destination / "licenses"
    notices.mkdir(exist_ok=True)
    # GUI.Forms and everything it links, as its installed SDK carries the notices; audio
    # is STXlib's own, so its notices are among them.
    toolkit_notices = sdk_notices(toolkit)
    shutil.copytree(toolkit_notices, notices / "GUIForms", dirs_exist_ok=True)
    # PlaySuite's own borrowed sources (it downloads none).
    shutil.copy2(ROOT / "shared/felt/LICENSE", notices / "Plan-Paint.txt")
    (destination / "README.txt").write_text(
        "PlaySuite\n\nA native collection of card games, puzzles and arcade scenes.\n"
        "Click a box to play or continue. Each game has Help in its command capsule.\n"
        "Music, Sound and Motion in the collection are master controls.\n"
        "Saves are per-user and remain separate from this application folder.\n"
        "Atom Probe, Four Pegs and Switchbox keep separate v2 saves; v1 saves remain intact.\n\n"
        "Source and release notes: https://github.com/falseywinchnet/games\n"
        "Font licenses accompany the fonts; other dependency notices are in licenses/.\n\n"
        "Crafted by Anthropic Claude General Reasoning Agents and OpenAI Codex General\n"
        "Reasoning Agents.\nSponsor: Rainstar\n", encoding="utf-8")


def write_manifest(bundle, system, architecture, revision=None):
    files = {}
    for path in sorted(bundle.rglob("*")):
        if path.is_file():
            files[path.relative_to(bundle).as_posix()] = hashlib.sha256(path.read_bytes()).hexdigest()
    manifest = {"version": project_version(), "source_revision": source_revision(revision),
                "system": system, "architecture": architecture,
                "toolkit_source_revision": toolkit_revision(), "files": files}
    (bundle / "package-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
