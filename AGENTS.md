This is not a paperwork exercise. Think and talk like an engineer, if you're reading this, you are an engineer.  Do not replace a requested objective with a nearby objective that is easier to implement and verify.

Be trustworthy and correct. 

## Roles

 There is only one Integrator and only one Coordinator at a time. 

The **Coordinator** turns what the owner wants into work, and answers for the whole of it. It writes each worker's task, gives any set of files to one worker at a time, has finished work reviewed, and decides the order in which it lands. It keeps track of every branch so that nothing is lost, records the owner's decisions in the owner's words, and brings the owner the choices that are the owner's to make. It does not write features or run builds. A coordinator may need to resume their work and memory on a new machine or with a new context. Their knowledge should always be kept in their desk.

A **Desk** is a folder in `malkuth-software/projects/desks/`, where context can be restored fresh to find what is decided, what needs progress and what is waiting. When you take a role, read its desk first. While you hold it, keep the desk true, so that if it were you, you could inherit its contents on a new machine at any moment without loss. Only the role's holder writes at its desk. Workers have no desk: they hand in one file per branch at the Coordinator's desk, and their report is the rest.

The **Integrator** makes separate pieces of work into one that builds. It merges finished branches, builds them together once, runs the tests, fixes small breakage, pushes, and sees CI through to green. A fault in the design goes back to the Coordinator with the evidence. It does not add features, redesign, or make a failure pass by weakening the test.

A **worker** writes a change and its tests, commits to its own branch, and reports what changed, what was not checked, and what would prove it wrong. It does not build, push or merge. You should aim to minimize tool calls and to intelligently chain tool requests, and if coding, to plan and then perform an edit correctly. Do not stop when your context fills, your autocompaction keeps you going. If your task looks wrong, say so before you do it.

When you find something that needs doing and is not your job, say so in your report. Someone has that job, and may already be doing it.

It is of vital importance that you carefully follow the coding styles established below, made prominent and featured here to ensure they will be followed.

# PlaySuite development

PlaySuite is one native C++20 application on GUI.Forms holding a collection of games.
The product is named PlaySuite, and its vendor is Malkuth Software (owner, 2026-10-27):
the installers' publisher, the bundle id `com.malkuthsoft.playsuite` and the Linux
package `playsuite`, which replaces 0.5.x's `rainstar-games` on install
(`tools/package_common.py` holds the names). Internal identifiers keep their old names
so builds, saves and installs carry over: the `games` executable and CMake project, the
`Rainstar/Games` save folders, and the Windows uninstall key `RainstarGames`, whose
entry an upgrade rewrites in 0.5.x's install folder (new installs go under
`Malkuth Software\PlaySuite`).

This file is the working agreement for anyone, person or model, changing the
collection. Read it first; then the document for the work in hand:
[docs/README.md](docs/README.md) indexes the rest.

## Where things live

- `games/<id>/`: one folder per game, discovered from its `GAME.json`. Adding a game
  edits nothing outside its folder. The README's game list is generated from each
  game's `GAME.json`, `about.md` and `screens/readme.jpg` by `tools/make_readme.py`;
  edit those files, run it, and commit the list with them (the `readme` check
  fails a pull request whose list is out of date). The Pocket Library, once a box on
  the shelf, is its own application in `malkuth-software/books`; its permanent id,
  24, stays retired here.
- `shared/<id>/`: engines several games build on, discovered from `ENGINE.json` and
  declared in a game's `GAME.json`: `render` (the 2D canvas, r3d and the surfaces),
  `ambient` (living 3D scenes), `cards` and `puzzles` (the card and puzzle engines),
  `grass`, `soil` and `paper` (materials), `coverage` (the mowing brain), `felt`
  (cloth, linked once by the suite). Each README is its guide;
  [new-games/guide/05-shared-engines.md](new-games/guide/05-shared-engines.md) indexes them.
- `src/`: only the shell and its services. The shelf (`shelf.*`) and the command
  capsule (`capsule.*`) are the shell; games expose commands through `CommandSource`
  (`suite.hpp`). The Music, Sound and Motion masters, their volumes and the card back
  live in one `SettingsStore` (`suite_settings.*`, file `playsuite-settings-v1.txt`),
  mirrored into GUI.Forms `Command`s and `Value`s by `SuiteModel`; every switch binds
  to it. Games declare persistent choices through `CommandSource::settings()`, shown
  on the shared Settings screen (`settings_sheet.*`). The help book and the Settings
  screen are printed on the paper engine's tile (`paper_sheet.*`). Volumes are applied
  to every voice by `PcmPlayer` buses. Live music is one engine, `src/music`: every
  game's score is a style there (`repertoire.hpp` names them, `live_composer.hpp` plays
  one on the device, `music_render <style>` renders one to a file), and a new score
  forks a style rather than starting a generator in its game. Controls are written as
  [new-games/guide/04-controls.md](new-games/guide/04-controls.md) says.
- `new-games/`: the kit. A model starting a game reads `new-games/AGENTS.md` first.
  Kit games are portable from the start, live only in `games/<id>/`, declare their
  engines in `GAME.json`, have no `incoming/` package, and add a `<id>_view_contract`
  test. `new-games/tools/check_game.py <id> --fetch-toolkit` is the gate.
- `authoring/`: offline production of music, sounds and card art
  (`authoring/playsuite_music/README.md` rebuilds the music and the card sounds).
- `incoming/`: delivered game packages, kept unchanged; `games/<id>/` holds the
  editable copy. Records, proposals, interviews, decisions and studies live on the
  `games` branch of `malkuth-software/notes`, not here.

## Rules that do not bend

- Preserve the complete collection and its behaviour. Never remove a game,
  substitute a simpler implementation, lower image or audio fidelity, drop
  animation or saved state, or disable or weaken a test to get a green build or a
  lower number. See [docs/PERFORMANCE.md](docs/PERFORMANCE.md) for what may be
  traded and what may not.
- Game and entry ids, enum values and save formats are permanent. Personal save data
  is not repository content; `GAMES_STATE_DIR` isolates test saves. Atom Probe, Four
  Pegs and Switchbox keep their `-v1.txt` saves untouched and use `-v2.txt`.
- Do not modify the GUI.Forms checkout to fix an application build. A reusable
  cross-platform capability becomes a GUI.Forms enhancement, coordinated with its
  owner and recorded in [docs/TOOLKIT_REQUESTS.md](docs/TOOLKIT_REQUESTS.md) until it
  lands; game-specific rules, assets and Sudoku generation policy stay here. Validate
  a new toolkit pin before adopting it.
- Threads use GUI.Forms' `Worker` and `AtomicThreadPool` and cancellation its
  `CancellationFlag`, never `std::thread` or `std::stop_token`. Link
  `GUIForms::Audio` or `GUIForms::Application`, never also static `GUIForms::Core`.
- Preserve demand-driven rendering and lazy game creation: a settled scene schedules
  no frames, a hidden game stops its timers, workers and sound, and a game is created
  the first time its box is opened.
- Rock Stack's rock construction runs concurrently: keep its shared mesh and
  stone-texture caches immutable after synchronized initialization; do not serialize
  the factory or remove parallel generation. Its cold-start test covers both mesh
  levels and compares concurrent with serial construction.
- Solitaire, Spider and FreeCell deal only what `games::generate_deal`
  (`shared/cards/solitaire_solver.cpp`, "Dealing") makes as it is wanted: winnable,
  proven by a line replayed through `Game`, and Easy, Medium or Hard by the reference
  player's wins in 20 games (19-20, 14-18, 6 or fewer). `shared/cards/dealer.*` keeps the
  next deals ready in the background. If the rules in `game.cpp` or the reference player
  change, run `ctest -L design` (the `solver` test) and re-measure the level shares
  quoted in the solver's "Dealing" note.
- Write new C++ in the house style
  ([new-games/guide/07-house-style.md](new-games/guide/07-house-style.md)) and run
  `python3 scripts/check-style.py` before publishing. Keep compile parallelism at two
  jobs when sharing a host with other work.
- Check every new layout at the window minimum, 600 × 420, and at scales 1 to 2.
- A new generated material or look is shown to the owner as labelled candidates,
  with sample text or play, before it goes into the shell or a game.

## Tests

CI tests only what is nondeterministic or depends on the platform: windows, drawing,
audio, files, threads and the shared engines. Deterministic game mechanics (rules,
solvers, simulations, generators) are checked at design time: their tests carry the
CTest label `design`, CI runs `ctest -LE design`, and whoever changes a game's rules
runs `ctest -L design` on the NUC. Label a new game's mechanics tests `design`. Design
tests never read a clock (`tests/test_design_tests_read_no_clock.py`).

Checks of wall time or cost (a minute of the banjo band, a paper tile, Rock Stack's
frame budgets, the Solitaire deal's frame spacing) are timing tests, label `timing`,
registered by `games_timing_test` (`cmake/TimingProof.cmake`) only when the build is
configured with `-DGAMES_TIMING_TESTS=ON`; default and design runs leave them out. A
timing test runs only for code whose timing is unproven. Its unit (a game or engine
folder) keeps `timing_proof.json`: per test, the digest of the inputs that decide the
measured code (the unit, the folders it compiles from, `devkit.toml` and `harness.lock`,
which pin GUI.Forms' floors and the compiler, and the GUI.Forms commit the build linked,
from `.ci/gui_forms-resolved.json`, which through GUI.Forms names STXlib) and the date
it passed. `tools/timing_proof.py gate` compares the current digest with the
recorded one: equal, the test exits 77 and CTest reports it skipped with the reason;
different or absent, the test runs. A pass prints the `tools/timing_proof.py record`
command and writes nothing; the integrator runs `ctest -L timing` on a build configured
with the option when it folds a change, runs each printed record command, and commits
the proofs with the change. `GAMES_TIMING_FORCE=1` runs every timing test regardless.

Build every target before running CTest; a build of `games` alone leaves stale test
executables that pass falsely.

## Building

[docs/BUILDING.md](docs/BUILDING.md) and `.github/workflows/applications.yml` are the
recipe for the complete application and its packages. PlaySuite takes GUI.Forms as
the devkit does: `devkit.toml` names its major and two floors (version 1.0.6 and
commit `1604fb1e5f078c7691e7d2d4674eb4c84ae8a90a`, GUI.Forms main on 2026-12-29), and
every build links the prebuilt SDK of the newest complete, green GUI.Forms build at or
above them; the devkit's build guard stops any configure that would compile GUI.Forms.
It follows GUI.Forms' LLVM 23.1.7 contract on every platform (macOS 14.0 Apple silicon,
built on the Linux build host; Windows 10; Ubuntu 24.04). Ogg Vorbis is decoded by
GUI.Forms' stx_vorbis; packages carry its notices.

Every change reaches `main` through a pull request; nobody pushes to `main`, people
and workflows alike. A pull request merges only when every check on its final head is
green. Every check runs in `applications.yml` (the core, text, audio and README
workflows are called from it), and its `PlaySuite CI summary` job, which always
reports, passes only when every other job passed or was not needed: it is the check
branch protection requires. Each push to `main` publishes a release (`tools/publication_version.py`:
`GAMES_BASE_VERSION` major.minor, patch = baseline patch + run number), so merge only
what is ready to ship on its own.

PlaySuite is a `gui_forms_devkit` product (`harness.toml` here is its project file;
`harness.lock` pins the devkit commit). Its checkout is the workspace root: the devkit
harness sits at `.devkit/`, the resolved SDK at `.sdk/gui-forms-sdk`, the notes at
`notes/` and `notes-games/` (the `games` branch of `malkuth-software/notes`, which holds
PlaySuite's records, proposals, interviews, decisions and studies), and build trees at
`.build/native-<platform>/games*`, all ignored. The devkit's
`bootstrap.sh --workspace DIR --project-file DIR/harness.toml` sets a workspace up; its
smoke build is `tools/harness_smoke.py` (the portable core with the harness's LLVM 23
toolchain file, then the `storage` test).

The portable core configures without GUI.Forms and builds every game core, engine
and their tests, but not the graphical application:

```sh
cmake -S . -B .build/portable-core -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAMES_BUILD_APPLICATION=OFF
cmake --build .build/portable-core --parallel 2
ctest --test-dir .build/portable-core --output-on-failure --timeout 120
```

The `core` job (`native-core.yml`) runs that profile on Windows x64 (the application's macOS leg compiles the cores on the build host),
Linux x64 and Linux arm64. The portable text and audio adapters have their own
workflows (`native-text.yml`, `runtime-assets.yml`), which run only for the changes
`tools/ci_changes.py` selects (it holds their paths); `tests/portable_text` and
`tests/portable_audio` are their consumers.

The `Sanitizers (Linux, ASan + UBSan + LSan)` job builds the portable core with the
harness's sanitizer options and runs every core test; any report fails it. Run the
same locally before publishing a change to the cores or engines:
`python3 tools/sanitize_core.py` (Windows has no LeakSanitizer; the tree is
`.build/native-<platform>/games-core-sanitize`). Memory errors and undefined behaviour
are defects, never accepted as flakes; `tools/sanitizer/lsan.supp` takes a leak only
with a comment naming why it is not one.

### Native builds

`python3 tools/build_in_house.py` builds and packages the application for the machine
it runs on against the resolved SDK (docs/BUILDING.md, "Local and in-house builds");
the tree is `.build/native-<platform>/games`. Keep it at two jobs on a shared host.

On macOS the native executable is `.build/native-macos-arm64/games/games.app/Contents/MacOS/games`. Use
`--list-games`, `--game <id> --standalone --dev`, or `--dev --script <file>` for
isolated native checks; a script is lines of `<milliseconds> <verb>` ending in
`quit`, with the verbs `help`, `shelf`, `open <id>`, `command <id>`, `action <code>`,
`key <name>`, `press <name>` and `release <name>` (a key held across lines), `click X Y`, `hover X Y`, `resize W H` and `capture <file.ppm>`.
`--profile-idle` measures a settled game. `GAMES_EXTRA_GAME_DIRS` lets a complete
external game folder be tested before it is copied into `games/`; clear it after the
experiment, and never commit fixture games or generated catalog files. Test module
addition and removal, sparse permanent ids, help, scrolling and old-save migration
without editing the shell, and run the full native suite after finalizing a catalog
change.

Report what was observed. Passing rules tests is not native, audio or
cross-platform validation; audio is judged by listening, and the person is sent the
files.
