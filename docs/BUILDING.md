# Build the complete collection

Use CMake 3.25 or later, Ninja and LLVM 23.1.7. The repository's `Build installable PlaySuite` workflow is the executable build recipe for each released platform. PlaySuite links the prebuilt GUI.Forms SDK and compiles none of GUI.Forms (apps inherit one tapeout), in the form of `malkuth-software/gui_forms_devkit`:

- `devkit.toml` pins GUI.Forms by its major and two floors: `minimum` (a version) and `minimum_revision` (a GUI.Forms commit). A build takes the newest complete, green GUI.Forms build (a `build-<sha>` pre-release carrying every platform's SDK) at or above both, and links that build's SDK. GUI.Forms makes no breaking change within a major; raise a floor in the commit that first uses newer API.
- `harness.lock` pins the devkit, whose `harness/` holds the resolver, the build guard, the toolchain file and the runtime tools. CI checks it out at `.devkit/` (`.github/actions/devkit-checkout`, with `HARNESS_PROJECT` this repository's `harness.toml`).
- `.github/actions/gui-forms-sdk` runs the devkit harness's `resolve_gui_forms.py resolve` (the record `.ci/gui_forms-resolved.json` names the build) and `fetch` (the SDK at the fixed `.sdk/gui-forms-sdk`, and the build's C++ runtime), then `restore_local.py runtime` on Linux. `cmake/GuiFormsSdk.cmake` includes the devkit's `DevkitBuildGuard.cmake`: it puts that SDK first on the package path, compiles through ccache with the environment the SDK was built in, and stops a configure or build that would compile GUI.Forms or miss the SDK, saying why.

On Windows, the devkit's `.github/actions/windows-tools` restores the tools its `harness/windows_toolchain.json` pins (LLVM 23.1.7's, CMake's, Ninja's and ccache's own release archives, checked by sha256), and the steps run on the runner's Git Bash. Every Windows compile targets x86_64-pc-windows-msvc on STXlib's own runtime at the resolved GUI.Forms commit (`.github/actions/windows-own-runtime`: GUI.Forms' `tools/own_runtime.py` from a sparse checkout of that commit reuses the build's runtime asset or builds it, and the configure takes that commit's `cmake/llvm-windows-msvc.cmake` with the options `tools/toolkit_configure.py toolchain` prints), never the runner's Visual C++ STL or Windows SDK, and `own_runtime.py evidence` proves each build read only the own runtime. On Linux, `install_linux_ci_packages.sh` installs a package profile of `harness.toml`. `compiler_identity.py` stops a job whose compiler is not LLVM 23.1.7, and `check_house_style.py` is the style gate (`scripts/check-style.py` is the contributors' copy of it).

macOS is built on the Linux build host, as every macOS target is (owner ruling, 2026-12-23): `gui-forms-sdk` fetches the macOS SDK, and the linux-x64 SDK of the same build at `.sdk/host-tools` for the build-time tools a cross build runs (`GUI_FORMS_HOST_TOOLS_DIR`); GUI.Forms' `tools/macos_cross.py prepare` at the resolved commit supplies STXlib at the commit stx pins, the gf1 `ld64.lld` for linux-x64 and STXlib's declaration-built runtimes, and the configure runs through STXlib's `cmake/macos-from-linux.cmake` under the fixed root `/tmp/macos-nuc/src`. A Mac (`application-macos-package`) only unpacks that tree, signs and packages it, and compiles nothing.

Threads use GUI.Forms' `AtomicThreadPool` and `Worker` (the shared `GUIForms::Threading` library, which `GUIForms::Audio` and `GUIForms::Application` both carry: never also link static Core); Ogg Vorbis is decoded by stx_vorbis, GUI.Forms' only Ogg decoder; audio loads are cancelled with `gui_forms::CancellationFlag`.

| Platform | Compiler | Minimum |
|---|---|---|
| macOS | the pinned LLVM 23.1.7 on the Linux build host, with STXlib's runtimes | macOS 14.0, Apple silicon only |
| Linux x64 and arm64 | LLVM's own 23.1.7 release archive (the devkit harness's `harness/linux_llvm.py`, sha256-pinned) | Ubuntu 24.04 |
| Windows | LLVM 23.1.7's own release archive (the devkit harness's `windows_toolchain.json`) | Windows 10 |

On macOS the app ships libc++, libc++abi and libunwind built for macOS 14 (`.build/toolchain/llvm-23.1.7-macos14`), and `tools/package_macos.py --runtime` copies those three libraries (about 1.6 MB) with their notices and audits the app's minimum. The workflow builds in the harness layout, `.build/native-<platform>/games`, with `CCACHE_BASEDIR` at the workspace.

The application uses public GUI.Forms APIs for native windows, input, presentation, text masks and audio, through the components `Application`, `Audio`, `TextMasks` and `AudioLoopTransport` (Four Pegs' and Liar's Dice's bar music is built on the loop transport). An SDK without those four components cannot build the application, and the configure stops. Games does not install or export an SDK. Apple framework adaptation is confined to GUI.Forms; Games compiles its application and game adapters as C++.

Prepare resources once with Python, Pillow and FFmpeg:

```sh
python3 tools/prepare_portable_assets.py --output build/runtime --ffmpeg ffmpeg
python3 tools/verify_portable_assets.py --runtime build/runtime
```

With the devkit checked out at `.devkit/` (`python3 <devkit>/harness/harness/lock.py checkout .devkit` reads `harness.lock`), the devkit harness's `devkit_build.py` resolves, fetches, restores the runtime (on Windows the own runtime), writes the build environment to `.ci/local-build-env.*` and configures; `tools/build_in_house.py` (below) adds the resource directory and the release version and packages the result. A manual configure, after `resolve_gui_forms.py resolve --devkit devkit.toml --workspace .` and `fetch --platform <platform> --workspace .`, with absolute paths:

```sh
cmake -S . -B .build/native-<platform>/games -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE=$PWD/.devkit/harness/harness/cmake/llvm.cmake \
  -DGAMES_RUNTIME_ASSET_DIR=<absolute-prepared-runtime-directory>
cmake --build .build/native-<platform>/games --parallel 2
ctest --test-dir .build/native-<platform>/games -LE design --output-on-failure --timeout 180
python3 scripts/check-style.py
```

On Linux, `GAMES_LLVM_RUNTIME` names the static runtime `restore_local.py runtime` verified or built, and the X11, Xcursor and ATK development packages of `harness.toml`'s `consumer` profile are installed. On Windows the toolchain file and the `-D` settings are the own runtime's (`.ci/local-build-env.*`).

Packaging scripts stage into a new output directory and refuse to overwrite an existing application folder:

```sh
python tools/package_windows.py --build <build> --toolkit .sdk/gui-forms-sdk --runtime-dir .sdk/gui-forms-sdk/bin --installer
python3 tools/package_macos.py --build <build> --toolkit .sdk/gui-forms-sdk --runtime .build/toolchain/llvm-23.1.7-macos14
python3 tools/package_linux.py --build <build> --toolkit .sdk/gui-forms-sdk
```

`--toolkit` is the GUI.Forms SDK the build linked: the scripts read GUI.Forms' notices from `share/licenses/GUIForms` and its fonts from `share/GUIForms/fonts`. package-manifest.json records the GUI.Forms commit from `.ci/gui_forms-resolved.json` (`toolkit_source_revision`; a package refuses to be made without that record) and `--source-revision <commit>`, the packaged commit; without it the scripts ask git for this checkout's HEAD.

Windows installer creation requires NSIS. Linux packaging requires patchelf and Debian packaging tools; its DEB records the actual shared-library dependencies. The Windows and macOS scripts copy and validate the native dependency closure. All packages include game data, toolkit fonts, game fonts, dependency notices and a resource manifest.

`tools/smoke_package.py <packaged-executable>` creates temporary isolated saves, removes asset/library overrides, launches the real native window, checks a presented frame and closes through the UI scheduler. Linux CI runs it inside Xvfb. It has a 60-second timeout. This complements CTest and manual visual/gameplay checks.

To publish a release, push a `v<version>` tag matching `project(Games VERSION ...)` after reviewing the platform runs. The workflow publishes installers, archives and SHA-256 checksums only after all four native application jobs pass.

Sponsor: Rainstar

## Local and in-house builds

`python3 tools/build_in_house.py` builds and packages PlaySuite for this machine's platform (`--platform <platform>` names another the host builds natively): the devkit harness's `devkit_build.py` steps resolve the pin (once; `--resolve` moves to the newest green build), fetch the SDK, restore or build the runtime and write the build environment; then PlaySuite is configured with the portable assets and the release version, compiled (its own sources only) and packaged into `dist/<platform>`. The portable assets are prepared with Pillow and FFmpeg, or taken from `--assets <dir>`, a set prepared on any host. A Windows installer needs `makensis` 3.10, a Debian package `dpkg-deb`. macOS from the Linux build host is CI's route (`.github/actions/gui-forms-sdk`).

A change that needs new GUI.Forms API raises `devkit.toml`'s floor to the GUI.Forms commit that has it, once a green build of it is published; until then nothing resolves to it. Reconfigure into a new build folder after moving to another resolved build only when the configure says so; the build guard checks the SDK on every configure and build.

## Test reuse in CI

The application and game-core workflows do not rerun a test whose inputs are unchanged
since it last passed (`tools/test_reuse.py`). Each test's key covers its platform and
profile, command line and properties, the compiler, and the git tree hashes of what it
depends on: a game's tests its own folder, the engines its `GAME.json` lists and any
`shared/` folder its build files name; an engine's tests that engine; the shell's tests
every game and engine; all of them the build files, `src/`, `tests/`, the kit, `assets/`
and the pinning and asset tools. A one-game change therefore runs that game's tests and
the shell's, nothing else.

Every release carries the results beside its packages, one small file per profile and
platform (`test-results-app-<platform>.json`, `test-results-core-<platform>.json`), so
they never expire. A run starts from the newest release's file and merges in the
results of the same workflow's last run for the same pull request; on main, the pull
request just merged. A re-pushed pull request, and the merge itself, therefore repeat
no test whose inputs are unchanged. When the git trees, the CTest listing or the
results cannot be read, every test runs.

What runs for a change:

- **Pull request:** the application jobs (all four platforms) and the game-core checks
  run the tests whose inputs changed. The text and audio workflows run only when their
  own code, tests, the four legacy games they exercise or the GUI.Forms pin change;
  assets and new games never trigger them (the application jobs already decode every
  prepared asset).
- **Main, after the merge:** the application jobs build, package and publish; their tests
  are reused from the pull request. The game-core checks do not run on main: the release
  takes their results from the merged pull request's run. The text and audio workflows,
  when their paths changed, skip entirely if the pull request's run passed on the same
  tree (`tools/test_reuse.py same-tree`).

Adding a game therefore runs, in its pull request, that game's tests and the shell's;
after the merge, only the packaging.
