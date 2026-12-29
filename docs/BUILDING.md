# Build the complete collection

Use CMake 3.25 or later, Ninja and LLVM 23.1.7. The repository's `Build installable PlaySuite` workflow is the executable build recipe for each released platform. GUI.Forms has its own repository, `malkuth-software/gui_forms`. The workflow checks out the commit `gui_forms.lock` pins into `gui_forms/`, and the template_harness commit PlaySuite's own `harness.lock` pins at `template_harness/` (`.github/actions/harness-checkout`, with `HARNESS_PROJECT` its `projects/games.toml`). Every job takes its tools from there. On Windows, the harness's `.github/actions/windows-tools` first restores the tools its `harness/windows_toolchain.json` pins (LLVM 23.1.7's, CMake's, Ninja's and ccache's own release archives, checked by sha256), and the steps run on the runner's Git Bash. Every Windows compile then targets x86_64-pc-windows-msvc on STXlib's own runtime (`.github/actions/windows-own-runtime`, the devkit's action: GUI.Forms' `tools/own_runtime.py` from a sparse checkout of the pinned commit builds it, an Actions cache keyed by `own_runtime.py key` keeps it, and the configure takes `cmake/llvm-windows-msvc.cmake` with the options `tools/toolkit_configure.py toolchain` prints), never the runner's Visual C++ STL or Windows SDK, and `own_runtime.py evidence` proves each build read only the own runtime. On Linux, `install_linux_ci_packages.sh` installs a package profile of the project file. `compiler_identity.py` stops a job whose compiler is not LLVM 23.1.7, `check_house_style.py` is the style gate (`scripts/check-style.py` is the contributors' copy of it), and the Linux runtime tools come from the harness too. macOS is built on the Linux build host, as every macOS target is (GUI.Forms' `.github/actions/macos-cross`: the build-time tools, STXlib at the commit stx pins, the gf1 `ld64.lld` for linux-x64 and STXlib's declaration-built runtimes, configured through STXlib's `cmake/macos-from-linux.cmake` under the fixed root `/tmp/macos-nuc/src`); a Mac (`application-macos-package`) only unpacks that tree, signs and packages it, and compiles nothing. It then fetches GUI.Forms' pinned text dependencies, builds its CPU renderer (Skia, from the pinned stx) on every platform, restores GUI.Forms' compiler cache from that release, and prepares the game resources. Threads use GUI.Forms' `AtomicThreadPool` and `Worker` (the shared `GUIForms::Threading` library, which `GUIForms::Audio` and `GUIForms::Application` both carry: never also link static Core); Ogg Vorbis is decoded by stx_vorbis, GUI.Forms' only Ogg decoder; audio loads are cancelled with `gui_forms::CancellationFlag`. A new pin requires a full rebuild of every consumer.

Every platform follows GUI.Forms' LLVM 23 contract (`gui_forms/docs/building/reusing-ci-caches.md`): one compiler, LLVM 23.1.7, named `clang`/`clang++` (`CC`, `CXX` and, on macOS, `OBJCXX`), and `-DCMAKE_TOOLCHAIN_FILE=<workspace>/gui_forms/cmake/llvm.cmake`.

| Platform | Compiler | Minimum |
|---|---|---|
| macOS | Homebrew `llvm@23` | macOS 14.0, Apple silicon only |
| Linux x64 and arm64 | LLVM's own 23.1.7 release archive (template_harness `harness/linux_llvm.py`, sha256-pinned) | Ubuntu 24.04 |
| Windows | LLVM 23.1.7's own release archive (template_harness `windows_toolchain.json`) | Windows 10 |

On macOS the compiler is Homebrew's, but the C++ runtime is not: Homebrew's libc++ requires macOS 26. GUI.Forms builds libc++, libc++abi and libunwind from pinned LLVM 23.1.7 source for macOS 14 (`gui_forms/tools/build_macos_runtimes.py`); set `GUI_FORMS_LLVM_RUNTIME` to that folder. The toolchain file adds its headers, libraries and the 14.0 minimum, and `tools/package_macos.py --runtime "$GUI_FORMS_LLVM_RUNTIME"` ships those three libraries (about 1.6 MB) with their notices and audits the app's minimum.

GUI.Forms publishes a compiler cache from each tested main build as the prerelease `build-<revision>`, for macOS arm64, Linux x64, Linux arm64 and Windows x64; the macOS archive also carries the runtime. `tools/restore_toolkit_cache.py <platform>` downloads the one for the pin, checks it against the digest recorded there and the revision in its manifest, and unpacks it; on macOS it then verifies the runtime against the local compiler and SDK and rebuilds it from source if they differ. The workflow builds in the harness layout, `.build/native-<platform>/games`, with `CCACHE_BASEDIR` at the workspace: three levels down, as GUI.Forms' own trees are, so cached toolkit objects match. A miss only compiles from source. Update the pin, the digests and the package revision in `tools/package_common.py` together.

The application uses public GUI.Forms APIs for native windows, input, presentation, text masks and audio, through the components `Application`, `Audio`, `TextMasks` and `AudioLoopTransport`. CI builds them from the pinned source (`GAMES_TOOLKIT_SOURCE_DIR`); a local build finds an installed GUI.Forms instead (below). An installed GUI.Forms without those four components cannot build the application. Games does not install or export an SDK. Apple framework adaptation is confined to GUI.Forms; Games compiles its application and game adapters as C++.

Prepare resources once with Python, Pillow and FFmpeg:

```sh
python3 tools/prepare_portable_assets.py --output build/runtime --ffmpeg ffmpeg
python3 tools/verify_portable_assets.py --runtime build/runtime
```

Fetch the toolkit text dependencies:

```sh
sh gui_forms/third_party/fetch_text_stack.sh
sh gui_forms/third_party/fetch_linebreak.sh
```

On Windows, the tools template_harness pins (`harness/windows_toolchain.py restore`) supply the compiler, CMake and Ninja. No Skia build is required. With absolute paths for the two resource directories:

```sh
cmake -S . -B build/app -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DGAMES_TOOLKIT_SOURCE_DIR=<absolute-gui_forms-checkout> \
  -DGAMES_RUNTIME_ASSET_DIR=<absolute-prepared-runtime-directory>
cmake --build build/app --parallel 2
ctest --test-dir build/app --output-on-failure --timeout 180
python3 scripts/check-style.py
```

On Linux, also install GN, Ninja, X11/Xcursor and ATK development packages. macOS and Linux build the toolkit's pinned CPU Skia archive (`gui_forms/third_party/build_skia_cpu.sh` or `build_skia_cpu_linux.sh`, which apply the same compiler, runtime and minimum) and pass `GUI_FORMS_SKIA_PREBUILT=ON` and `GUI_FORMS_SKIA_OUT` to the complete application configure. See the workflow for the exact commands.

Packaging scripts stage into a new output directory and refuse to overwrite an existing application folder:

```sh
python tools/package_windows.py --build build/app --toolkit <gui-forms-sdk-prefix> --runtime-dir <mingw64-bin> --installer
python3 tools/package_macos.py --build build/app --toolkit <gui-forms-sdk-prefix> --runtime <macos-14-llvm-runtime>
python3 tools/package_linux.py --build build/app --toolkit <gui-forms-sdk-prefix>
```

`--toolkit` is an installed GUI.Forms SDK prefix (the lockstep prefix, or `cmake --install <build>/toolkit --prefix <dir>` after a source build): the scripts read GUI.Forms' notices from `share/licenses/GUIForms` and its fonts from `share/GUIForms/fonts`. `--source-revision <commit>` records the packaged commit in package-manifest.json; without it the scripts ask git for this checkout's HEAD.

Windows installer creation requires NSIS. Linux packaging requires patchelf and Debian packaging tools; its DEB records the actual shared-library dependencies. The Windows and macOS scripts copy and validate the native dependency closure. All packages include game data, toolkit fonts, game fonts, dependency notices and a resource manifest.

`tools/smoke_package.py <packaged-executable>` creates temporary isolated saves, removes asset/library overrides, launches the real native window, checks a presented frame and closes through the UI scheduler. Linux CI runs it inside Xvfb. It has a 60-second timeout. This complements CTest and manual visual/gameplay checks.

To publish a release, push a `v<version>` tag matching `project(Games VERSION ...)` after reviewing the platform runs. The workflow publishes installers, archives and SHA-256 checksums only after all four native application jobs pass.

Sponsor: Rainstar

## Local builds

A development machine builds against one installed GUI.Forms, the lockstep prefix every product on that machine shares; it does not need a GUI.Forms source tree. The coordinator builds it from a merged GUI.Forms main commit with `--features all` and records it in `D:/malkuth/cache/lockstep/current-<target>.json` (`prefix`, `compiler`, `ccache_dir`, `lang`). Leave `GAMES_TOOLKIT_SOURCE_DIR` empty and pass the prefix as `CMAKE_PREFIX_PATH`; CMake then runs `find_package(GUIForms COMPONENTS Application Audio TextMasks AudioLoopTransport)`, takes the fonts from the package's `GUIForms_FONT_DIR`. GUI.Forms is one module: its static archives link into each program, so no GUI.Forms library is copied beside the executables. The toolchain file is the harness copy, `template_harness/harness/cmake/llvm.cmake`. A change that needs a GUI.Forms change waits until that change is merged and a new lockstep is recorded.

On Windows, with the record's compiler directory (the restored LLVM's `bin`) first on `PATH`, `CCACHE_DIR` set to the record's `ccache_dir`, `CCACHE_BASEDIR` at the checkout, `CCACHE_COMPILERCHECK=content` and `LANG=en_US.UTF-8`:

```sh
cmake -S . -B .build/native-windows-x64/games -G Ninja -DCMAKE_BUILD_TYPE=Release   -DCMAKE_TOOLCHAIN_FILE=$PWD/template_harness/harness/cmake/llvm.cmake   -DCMAKE_PREFIX_PATH=<record prefix>   -DGAMES_RUNTIME_ASSET_DIR=<absolute-prepared-runtime-directory>   -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
cmake --build .build/native-windows-x64/games
ctest --test-dir .build/native-windows-x64/games -LE design --output-on-failure
```

Reconfigure into a new build folder when moving between a source-built and an installed GUI.Forms; the old folder's cache keeps the other's settings.

## In-house builds

`python3 tools/build_in_house.py` builds and packages PlaySuite for every target in turn, and `--target <target>` for one; a target that fails is named and the others go on, and the command then fails. It takes the GUI.Forms SDK for `gui_forms.lock` from the build host's tapeouts and, when it is missing, builds it first, which compiles only what changed since the kept build (template_harness `docs/tapeout-setup.md` sets the host up). The application's own build fails if a GUI.Forms, stx or STXlib source was compiled. The packages go to `dist/<target>`, with `tapeout.json` naming what they were made from. Targets are `linux-x64`, `linux-arm64`, `macos-arm64` and `windows-x64`. For macOS the output is one `*.macos-input.tar.gz` for each application, not yet signed: template_harness's `harness/macos_release.py send` puts it on the draft release, and the workflow `macos-package.yml` signs it and makes the packages with Apple's tools. The portable assets are prepared with Pillow and FFmpeg, or taken from `--assets <dir>`, a set prepared on any host. A Windows installer needs `makensis` 3.10, a Debian package `dpkg-deb`.

It needs a template_harness checkout that has `harness/tapeout_app.py` (in or beside this checkout, or named by `HARNESS_TAPEOUT_TOOLS`) and this host's tapeout configuration; template_harness's `docs/adopting.md`, "One tapeout for every application", describes both. GitHub's workers use their own workflows.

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
