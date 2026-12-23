"""Build and package PlaySuite over the GUI.Forms tapeout its pin names.

    python3 tools/build_in_house.py                     every target in turn
    python3 tools/build_in_house.py --target linux-x64  one target

The in-house build: it links the GUI.Forms SDK that template_harness's
harness/tapeout.py keeps for the commit gui_forms.lock pins,
compiles PlaySuite's own sources alone, and packages them with this
repository's packager into dist/<target>. It builds that tapeout first
when it is missing, and fails when a toolkit source was compiled in its own
build. GitHub's workers build with their own
workflows instead. template_harness is found through
HARNESS_TAPEOUT_TOOLS (its harness/ folder), else in or beside this checkout.
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import subprocess
import sys

ROOT: Path = Path(__file__).resolve().parents[1]


def harness_folder() -> Path:
    candidates: list[Path] = [ROOT / 'template_harness/harness', ROOT.parent / 'template_harness/harness']
    if os.environ.get('HARNESS_TAPEOUT_TOOLS'):
        candidates.insert(0, Path(os.environ['HARNESS_TAPEOUT_TOOLS']))
    folder: Path
    for folder in candidates:
        if (folder / 'tapeout_app.py').is_file():
            return folder
    raise SystemExit('No template_harness with harness/tapeout_app.py: set HARNESS_TAPEOUT_TOOLS to its harness folder')


sys.path.insert(0, str(harness_folder()))
import tapeout_app  # noqa: E402
from tapeout_app import App, Built  # noqa: E402
from publication_version import baseline  # noqa: E402


def assets_of(built: Built) -> Path:
    """The verified portable assets: --assets, else prepared here with Pillow and FFmpeg.

    They do not depend on the target or the host, so one host's set serves the others."""
    given: Path | None = built.arguments.assets
    folder: Path = given.resolve() if given is not None else ROOT / '.build/in-house/assets'
    commands: list[list[str]] = [[sys.executable, '-B', 'tools/verify_portable_assets.py', '--runtime', str(folder)]]
    if given is None:
        commands.insert(0, [sys.executable, '-B', 'tools/prepare_portable_assets.py', '--output', str(folder),
                            '--ffmpeg', built.arguments.ffmpeg])
    command: list[str]
    for command in commands:
        subprocess.run(command, cwd=ROOT, check=True)
    return folder


def options(built: Built) -> list[str]:
    return ['-DGAMES_RUNTIME_ASSET_DIR=' + assets_of(built).as_posix(),
            '-DGAMES_RELEASE_VERSION=' + built.version,
            '-DGAMES_TOOLKIT_SOURCE_DIR=']


def package(built: Built) -> list[list[str]]:
    command: list[str] = [sys.executable, '-B', str(ROOT / f'tools/package_{built.system}.py'),
                          '--build', str(built.build), '--toolkit', str(built.sdk), '--output', str(built.output),
                          '--source-revision', built.revision]
    if built.system == 'linux':
        command += ['--target', built.target, '--depends', tapeout_app.package_depends(built, ('games',))]
    elif built.system == 'windows':
        command += ['--arch', built.arch, '--installer']
    else:
        command += ['--runtime', str(built.runtime)]
    return [command]


def add_arguments(parser: argparse.ArgumentParser) -> None:
    parser.add_argument('--assets', type=Path, help='portable assets prepared before (tools/prepare_portable_assets.py)')
    parser.add_argument('--ffmpeg', default='ffmpeg', help='the FFmpeg that prepares them when --assets is not given')


APP: App = App(name='playsuite', root=ROOT, targets=('games',), options=options, package=package,
               arguments=add_arguments, version=lambda: baseline(ROOT),
               environment=lambda built: {'GAMES_RELEASE_VERSION': built.version})

if __name__ == '__main__':
    raise SystemExit(tapeout_app.main(APP))
