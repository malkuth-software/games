"""Build and package PlaySuite on this machine against the prebuilt GUI.Forms SDK.

    python3 tools/build_in_house.py [--platform P] [--resolve] [--jobs N]
                                    [--assets DIR] [--ffmpeg PATH]

The in-house build, in the devkit's form: the devkit harness (harness.lock,
checked out at .devkit/, or GUI_FORMS_DEVKIT_HARNESS_ROOT naming a
gui_forms_devkit's harness/) resolves devkit.toml's GUI.Forms pin to one green
build, unpacks that build's SDK at .sdk/gui-forms-sdk and restores or builds
the C++ runtime it links (on Windows STXlib's own runtime), exactly as its
harness/harness/devkit_build.py does for any devkit app. This then configures
PlaySuite with the verified portable assets and the release version, compiles
PlaySuite's own sources alone (the build guard in CMakeLists.txt stops a build
that would compile GUI.Forms) and packages them with this repository's
packager into dist/<platform>.

P is this machine's platform unless given (windows-x64, windows-arm64,
linux-x64, linux-arm64, macos-arm64); the SDK is the one the record at
.ci/gui_forms-resolved.json names, resolved again with --resolve. macOS from
the Linux build host is CI's route (.github/actions/gui-forms-sdk).
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT: Path = Path(__file__).resolve().parents[1]


def harness_folder() -> Path:
    """The devkit harness's tool directory (harness/harness), which holds devkit_build.py."""
    candidates: list[Path] = [ROOT / '.devkit/harness/harness', ROOT.parent / 'gui_forms_devkit/harness/harness']
    if os.environ.get('GUI_FORMS_DEVKIT_HARNESS_ROOT'):
        candidates.insert(0, Path(os.environ['GUI_FORMS_DEVKIT_HARNESS_ROOT']) / 'harness')
    folder: Path
    for folder in candidates:
        if (folder / 'devkit_build.py').is_file():
            return folder
    raise SystemExit('No devkit harness with harness/devkit_build.py: check gui_forms_devkit out at .devkit/ at the '
                     'commit harness.lock pins, or set GUI_FORMS_DEVKIT_HARNESS_ROOT to its harness/ folder')


HARNESS: Path = harness_folder()
sys.path.insert(0, str(HARNESS))
sys.path.insert(0, str(ROOT / 'tools'))
import devkit_build  # noqa: E402
from publication_version import baseline  # noqa: E402

MACOS_RUNTIME: Path = ROOT / '.build/toolchain/llvm-23.1.7-macos14'


def assets_of(arguments: argparse.Namespace) -> Path:
    """The verified portable assets: --assets, else prepared here with Pillow and FFmpeg.

    They do not depend on the target or the host, so one host's set serves the others."""
    given: Path | None = arguments.assets
    folder: Path = given.resolve() if given is not None else ROOT / '.build/in-house/assets'
    commands: list[list[str]] = [[sys.executable, '-B', 'tools/verify_portable_assets.py', '--runtime', str(folder)]]
    if given is None:
        commands.insert(0, [sys.executable, '-B', 'tools/prepare_portable_assets.py', '--output', str(folder),
                            '--ffmpeg', arguments.ffmpeg])
    command: list[str]
    for command in commands:
        subprocess.run(command, cwd=ROOT, check=True)
    return folder


def package_command(platform: str, build: Path, output: Path, revision: str) -> list[str]:
    """This repository's packager for the platform, over the build and the fetched SDK."""
    system: str = platform.split('-', 1)[0]
    sdk: Path = ROOT / '.sdk/gui-forms-sdk'
    command: list[str] = [sys.executable, '-B', str(ROOT / f'tools/package_{system}.py'), '--build', str(build),
                          '--toolkit', str(sdk), '--output', str(output), '--source-revision', revision]
    if system == 'windows':
        command += ['--runtime-dir', str(sdk / 'bin'), '--arch', platform.split('-', 1)[1], '--installer']
    elif system == 'macos':
        command += ['--runtime', os.environ.get('GAMES_LLVM_RUNTIME') or str(MACOS_RUNTIME)]
    return command


def source_revision() -> str:
    completed: subprocess.CompletedProcess[str] = subprocess.run(['git', '-C', str(ROOT), 'rev-parse', 'HEAD'],
                                                                 capture_output=True, text=True, check=True)
    return completed.stdout.strip()


def build(arguments: argparse.Namespace) -> None:
    platform: str = arguments.platform or devkit_build.host_platform_name()
    version: str = baseline(ROOT)
    os.environ['GAMES_RELEASE_VERSION'] = version
    options: devkit_build.Options = devkit_build.Options(
        app=ROOT, project=ROOT / 'harness.toml', platform=platform, resolve=arguments.resolve, configure_only=True,
        tests=False, jobs=arguments.jobs, shared_ccache=devkit_build.shared_ccache(None, dict(os.environ)))
    devkit_build.check_inputs(options)
    if devkit_build.windows_target.is_windows_platform(platform):
        os.environ[devkit_build.windows_target.GENERIC_VARIABLE] = (
            devkit_build.windows_target.by_platform(platform).arch)
    # Steps 1 to 5 of devkit_build.py: resolve, fetch, the runtime, the build environment.
    settings: list[tuple[str, str]] = []
    step: devkit_build.Step
    for step in devkit_build.preparation(options):
        printed: str = devkit_build.run(options, step)
        if step.settings:
            settings.extend(devkit_build.settings_of(printed))
    devkit_build.run(options, devkit_build.environment_step(options, settings))
    # Its configure, with PlaySuite's own settings; then PlaySuite's compile and package.
    configure: devkit_build.Step = devkit_build.build_steps(options, settings, True)[0]
    configure.command += ['-DGAMES_RUNTIME_ASSET_DIR=' + assets_of(arguments).as_posix(),
                          '-DGAMES_RELEASE_VERSION=' + version]
    devkit_build.run(options, configure)
    tree: Path = devkit_build.build_dir(options)
    devkit_build.run(options, devkit_build.Step('building', ['cmake', '--build', str(tree), '--parallel',
                                                             str(arguments.jobs)]))
    output: Path = ROOT / 'dist' / platform
    if output.exists():
        shutil.rmtree(output)
    devkit_build.run(options, devkit_build.Step('packaging', package_command(platform, tree, output,
                                                                             source_revision())))
    print('Packaged PlaySuite ' + version + ' for ' + platform + ' in ' + str(output), flush=True)


def main(argv: list[str] | None = None) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--platform', choices=devkit_build.PLATFORMS, default='')
    parser.add_argument('--resolve', action='store_true', help='resolve GUI.Forms again (the newest green build)')
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--assets', type=Path, help='portable assets prepared before (tools/prepare_portable_assets.py)')
    parser.add_argument('--ffmpeg', default='ffmpeg', help='the FFmpeg that prepares them when --assets is not given')
    arguments: argparse.Namespace = parser.parse_args(argv)
    try:
        build(arguments)
    except devkit_build.BuildError as error:
        print('build_in_house: ' + str(error), file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
