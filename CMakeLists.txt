cmake_minimum_required(VERSION 3.25)
set(GAMES_BASE_VERSION "0.6.0")
set(GAMES_RELEASE_VERSION "$ENV{GAMES_RELEASE_VERSION}" CACHE STRING "Release version from the tested publication workflow")
if(GAMES_RELEASE_VERSION STREQUAL "")
  set(GAMES_RELEASE_VERSION "${GAMES_BASE_VERSION}")
endif()
if(NOT GAMES_RELEASE_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
  message(FATAL_ERROR "GAMES_RELEASE_VERSION must be a numeric major.minor.patch")
endif()
project(Games VERSION ${GAMES_RELEASE_VERSION} LANGUAGES C CXX)
# The macOS programs and probes compile Objective-C++ at this level
# (cmake/Application.cmake, games/*/src/*.mm); GUI.Forms enables it only in its own directory.
if(APPLE)
  enable_language(OBJCXX)
endif()
# Every program in one folder on Windows (GUI.Forms is one module and ships no DLL; any
# other DLL a build makes is found beside the programs).
if(WIN32)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()
set(GAMES_RUNTIME_ASSET_DIR "" CACHE PATH "Complete verified portable runtime assets")
option(GAMES_BUILD_APPLICATION "Build the complete graphical game collection and UI tests" ON)
# The capsule title loads Barlow Condensed through GUI.Forms' app-font API (claude/app-fonts,
# 2558e326c); turn it off only to build against a GUI.Forms without that API.
option(GAMES_GUI_FORMS_APP_FONTS "Load the capsule title's face through GUI.Forms' app-font API" ON)
# GUI.Forms' headers come in as ordinary include directories, not system ones: the
# compiler searches system directories after every -I, and on macOS /usr/local/include
# is one of them, so a stale GUI.Forms installed there would otherwise shadow the SDK
# this build was configured with. Set before any target is made.
set(CMAKE_NO_SYSTEM_FROM_IMPORTED ON)
enable_testing()
add_executable(dogfood_tests tests/dogfood_tests.cpp src/dogfood.cpp)
target_include_directories(dogfood_tests PRIVATE src)
target_compile_features(dogfood_tests PRIVATE cxx_std_20)
add_test(NAME dogfood COMMAND dogfood_tests)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()
# GUI.Forms comes from one of two places:
# - an installed GUI.Forms found by find_package (CMAKE_PREFIX_PATH or GUIForms_DIR): the
#   lockstep prefix every product on a development machine shares, built with
#   --features all so it installs Application, Audio, TextMasks and AudioLoopTransport
#   (docs/BUILDING.md, "Local builds");
# - a GUI.Forms source tree in GAMES_TOOLKIT_SOURCE_DIR, built here with the options below:
#   CI builds its pinned, pushed commit this way.
set(GAMES_GUI_FORMS_INSTALLED OFF)
if(GAMES_BUILD_APPLICATION)
  set(GAMES_TOOLKIT_SOURCE_DIR "" CACHE PATH "GUI.Forms source to build with the application; empty to use an installed GUI.Forms")
endif()
# GUI.Forms on Linux builds against LLVM's libc++ 23 and libc++abi (cp33; owner, 2026-11-15),
# and an application that links it must use the same C++ library: gui_forms/cmake/llvm.cmake
# passes -stdlib=libc++. A tree that would compile against libstdc++ is refused here, as
# GUI.Forms' own configure refuses it, rather than at the first link or library difference.
# A shipped program also has no native library dependency (owner, 2026-11-15): the toolchain
# links libc++, libc++abi and libunwind statically (-nostdlib++ and the archives last on every
# C++ link line, GUI.Forms 39d2ea6b0), and a tree whose link line would take them shared is
# refused too. tools/package_linux.py checks the result with readelf and ldd.
if(GAMES_BUILD_APPLICATION AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  include(CheckCXXSourceCompiles)
  check_cxx_source_compiles([=[
#include <version>
#if !defined(_LIBCPP_VERSION) || _LIBCPP_VERSION < 230000 || _LIBCPP_VERSION >= 240000
#error "not libc++ 23"
#endif
int main() { return 0; }
]=] GAMES_LINUX_LIBCXX_22)
  # GUI.Forms' toolchain file reports a static libc++, libc++abi and libunwind
  # (the harness's runtime, GUI_FORMS_LLVM_RUNTIME) as GUI_FORMS_STATIC_CXX_RUNTIME.
  if(NOT GUI_FORMS_STATIC_CXX_RUNTIME)
    message(FATAL_ERROR "PlaySuite on Linux links libc++, libc++abi and libunwind statically: configure "
                        "with gui_forms/cmake/llvm.cmake and GUI_FORMS_LLVM_RUNTIME naming the "
                        "harness's static Linux runtime (template_harness/harness/build_linux_runtimes.py)")
  endif()
  if(NOT GAMES_LINUX_LIBCXX_22)
    # Not cached as a failure: the next configure checks again.
    unset(GAMES_LINUX_LIBCXX_22 CACHE)
    message(FATAL_ERROR "PlaySuite on Linux builds against libc++ 23 and libc++abi, as GUI.Forms does: "
                        "configure with gui_forms/cmake/llvm.cmake and install libc++-23-dev and "
                        "libc++abi-23-dev")
  endif()
endif()
if(GAMES_BUILD_APPLICATION AND GAMES_TOOLKIT_SOURCE_DIR STREQUAL "")
  find_package(GUIForms 1.0 CONFIG REQUIRED COMPONENTS Application Audio TextMasks AudioLoopTransport)
  set(GAMES_GUI_FORMS_INSTALLED ON)
  message(STATUS "GUI.Forms: installed package ${GUIForms_DIR}")
elseif(GAMES_BUILD_APPLICATION)
  if(NOT EXISTS "${GAMES_TOOLKIT_SOURCE_DIR}/include/gui_forms/text_mask.hpp")
    message(FATAL_ERROR "GAMES_TOOLKIT_SOURCE_DIR (${GAMES_TOOLKIT_SOURCE_DIR}) is not a GUI.Forms source tree with text masks; leave it empty to use an installed GUI.Forms.")
  endif()
  set(GUI_FORMS_BUILD_GALLERY OFF CACHE BOOL "" FORCE)
  set(GUI_FORMS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(GUI_FORMS_BUILD_AUDIO ON CACHE BOOL "" FORCE)
  set(GUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT ON CACHE BOOL "" FORCE)
  # GUI.Forms' own Vorbis decoder; forced so an older build folder cannot keep stb.
  set(GUI_FORMS_AUDIO_VORBIS_BACKEND stx CACHE STRING "" FORCE)
  set(GUI_FORMS_BUILD_TEXT_MASKS ON CACHE BOOL "" FORCE)
  # forms/playsuite.form is compiled at build time.
  set(GUI_FORMS_BUILD_FORM_COMPILER ON CACHE BOOL "" FORCE)
  # Every host draws with GUI.Forms' CPU Skia (built from the pinned stx); the Win32
  # host requires it since stage SK3.
  set(GUI_FORMS_ENABLE_SKIA ON CACHE BOOL "" FORCE)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(GUI_FORMS_ENABLE_LINUX_HOST ON CACHE BOOL "" FORCE)
  endif()
  add_subdirectory("${GAMES_TOOLKIT_SOURCE_DIR}" toolkit EXCLUDE_FROM_ALL)
  # gui_forms_add_theme reads GUI_FORMS_THEME_EMBED_SCRIPT, which the toolkit sets only in
  # its own directory scope (and its module will not run twice), so it is set here too.
  set(GUI_FORMS_THEME_EMBED_SCRIPT "${GAMES_TOOLKIT_SOURCE_DIR}/cmake/GUIFormsThemeEmbed.cmake")
  set(GUIForms_FONT_DIR "${GAMES_TOOLKIT_SOURCE_DIR}/assets/fonts")
endif()
add_library(game_paths src/runtime_paths.cpp src/game_data.cpp)
target_include_directories(game_paths PUBLIC src)
add_library(game_rules shared/cards/game.cpp src/storage.cpp src/suite_settings.cpp src/scores.cpp games/sudoku/src/sudoku.cpp shared/puzzles/puzzles.cpp)
target_include_directories(game_rules PUBLIC src shared/cards shared/puzzles games/sudoku/src)
target_link_libraries(game_rules PUBLIC game_paths)
# With GUI.Forms the masters live in its settings store (gui_forms::Settings);
# a rules-only build keeps the settings file alone.
if(GAMES_BUILD_APPLICATION)
  target_link_libraries(game_rules PUBLIC GUIForms::Application)
  target_compile_definitions(game_rules PUBLIC GAMES_SETTINGS_STORE=1)
endif()
add_library(game_raster shared/puzzles/puzzle_render.cpp shared/puzzles/puzzle_image.cpp)
target_link_libraries(game_raster PUBLIC game_rules render_core)
add_executable(raster_tests tests/raster_tests.cpp)
target_link_libraries(raster_tests PRIVATE game_raster)
add_test(NAME raster COMMAND raster_tests)
# The felt (shared/felt) drawn with helper threads matches it drawn alone.
add_executable(felt_tests tests/felt_tests.cpp shared/felt/carpet.cpp shared/felt/image.cpp)
target_include_directories(felt_tests PRIVATE shared/felt)
target_compile_features(felt_tests PRIVATE cxx_std_20)
target_link_libraries(felt_tests PRIVATE Threads::Threads)
add_test(NAME felt COMMAND felt_tests)
# The music engine (src/music): the instruments, the band, and every game's live score.
# Portable: the games' cores, the renderer and the tests use it as the application does.
add_library(music_core STATIC
  src/music/band.cpp
  src/music/instruments.cpp
  src/music/instruments_lounge.cpp
  src/music/repertoire.cpp
  src/music/styles/banjo_band.cpp
  src/music/styles/glasshouse.cpp
  src/music/styles/heavenly_harp.cpp
  src/music/styles/island_band.cpp
  src/music/styles/koto_garden.cpp
  src/music/styles/lounge_band.cpp
  src/music/styles/marimba_band.cpp
  src/music/styles/maze_band.cpp
  src/music/styles/song_band.cpp
  src/music/styles/songs.cpp)
target_include_directories(music_core PUBLIC src/music)
target_compile_features(music_core PUBLIC cxx_std_20)
if(NOT MSVC)
  target_compile_options(music_core PRIVATE -Wall -Wextra)
endif()
add_executable(music_render tools/music_render.cpp)
target_link_libraries(music_render PRIVATE music_core)
add_executable(music_tests tests/music_tests.cpp)
target_link_libraries(music_tests PRIVATE music_core)
add_test(NAME music COMMAND music_tests)
# The sanitized tree (tools/sanitize_core.py) runs several times slower; it raises this.
set(GAMES_TEST_TIMEOUT_SCALE 1 CACHE STRING "Multiplier for the shell's own test timeouts")
math(EXPR games_music_timeout "120 * ${GAMES_TEST_TIMEOUT_SCALE}")
set_tests_properties(music PROPERTIES TIMEOUT ${games_music_timeout})
# Sudoku's generator: the C++ port of the owner's engine.mjs, exact to the last bit of
# every score (sudoku_engine.hpp). A fused multiply-add would round differently.
add_library(sudoku_generator games/sudoku/src/sudoku_engine.cpp games/sudoku/src/sudoku_generator.cpp)
target_link_libraries(sudoku_generator PUBLIC game_rules)
if(NOT MSVC)
  target_compile_options(sudoku_generator PRIVATE -ffp-contract=off)
endif()
find_package(Threads REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(GAMES_EXTRA_GAME_DIRS "" CACHE STRING "Additional game folders to test before copying into games/")
file(GLOB module_manifests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/games/*/GAME.json"
  "${CMAKE_CURRENT_SOURCE_DIR}/shared/*/ENGINE.json")
set(catalog_arguments)
foreach(directory IN LISTS GAMES_EXTRA_GAME_DIRS)
  list(APPEND catalog_arguments --extra "${directory}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${directory}/GAME.json")
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${module_manifests} "${CMAKE_CURRENT_SOURCE_DIR}/tools/game_catalog.py")
set(GAMES_CATALOG_DIR "${CMAKE_CURRENT_BINARY_DIR}/catalog")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/game_catalog.py"
  --root "${CMAKE_CURRENT_SOURCE_DIR}" --generate "${GAMES_CATALOG_DIR}" ${catalog_arguments}
  RESULT_VARIABLE catalog_result OUTPUT_VARIABLE catalog_output ERROR_VARIABLE catalog_error)
if(NOT catalog_result EQUAL 0)
  message(FATAL_ERROR "Game catalog: ${catalog_error}")
endif()
include_directories("${GAMES_CATALOG_DIR}")
include(cmake/TimingProof.cmake)
include("${GAMES_CATALOG_DIR}/game_modules.cmake")
add_test(NAME game_catalog COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/game_catalog_tests.py")
if(GAMES_BUILD_APPLICATION)
  include(cmake/Application.cmake)
endif()
# Tests labelled `design` check deterministic game mechanics. They run when a game is designed
# or its rules change (ctest -L design), not in CI, which keeps what depends on the platform
# (ctest -LE design). Design tests never read a clock (tests/test_design_tests_read_no_clock.py);
# checks of wall time or cost are timing tests (cmake/TimingProof.cmake).
add_executable(rules_tests tests/rules_tests.cpp)
target_link_libraries(rules_tests PRIVATE game_rules)
add_test(NAME rules COMMAND rules_tests)
set_tests_properties(rules PROPERTIES LABELS design)
add_library(game_solver shared/cards/solitaire_solver.cpp)
target_link_libraries(game_solver PUBLIC game_rules)
add_executable(solver_tests tests/solver_tests.cpp)
target_link_libraries(solver_tests PRIVATE game_solver)
add_test(NAME solver COMMAND solver_tests)
set_tests_properties(solver PROPERTIES LABELS design)

add_executable(storage_tests tests/storage_tests.cpp)
target_link_libraries(storage_tests PRIVATE game_rules)
add_test(NAME storage COMMAND storage_tests)
add_executable(settings_tests tests/settings_tests.cpp)
target_link_libraries(settings_tests PRIVATE game_rules)
add_test(NAME settings COMMAND settings_tests)
add_executable(sudoku_tests tests/sudoku_tests.cpp)
target_link_libraries(sudoku_tests PRIVATE sudoku_generator)
target_compile_definitions(sudoku_tests PRIVATE GAMES_TEST_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
add_test(NAME sudoku COMMAND sudoku_tests)
set_tests_properties(sudoku PROPERTIES LABELS design)
# The native generator reproduces the JavaScript engine's corpus on every platform: not
# `design`, because a platform's compiler or C library is what could break it.
add_executable(sudoku_engine_tests tests/sudoku_engine_tests.cpp)
target_link_libraries(sudoku_engine_tests PRIVATE sudoku_generator)
target_compile_definitions(sudoku_engine_tests PRIVATE GAMES_TEST_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
  GAMES_TEST_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
add_test(NAME sudoku_engine COMMAND sudoku_engine_tests)

add_executable(puzzle_tests tests/puzzle_tests.cpp)
target_link_libraries(puzzle_tests PRIVATE game_rules)
add_test(NAME puzzles COMMAND puzzle_tests)
set_tests_properties(puzzles PROPERTIES LABELS design)
foreach(test_target parrots_rules_tests liarsdice_rules_tests penthesheep_rules_tests koikoi_rules_tests rules_tests solver_tests ui_tests storage_tests audio_tests sudoku_tests sudoku_engine_tests puzzle_tests collection_ui_tests eggy_sim_tests switchbox_rules_tests switchbox_storage_tests switchbox_actor_tests atomprobe_rules_tests atomprobe_storage_tests fourpegs_rules_tests fourpegs_storage_tests)
  if(NOT TARGET ${test_target})
    continue()
  endif()
  if(MSVC)
    target_compile_options(${test_target} PRIVATE /UNDEBUG)
  else()
    target_compile_options(${test_target} PRIVATE -UNDEBUG)
  endif()
endforeach()

# Keep assertions active in every registered test, including newly discovered modules.
get_property(all_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(test_target IN LISTS all_targets)
  if(test_target MATCHES "_tests$")
    if(MSVC)
      target_compile_options(${test_target} PRIVATE /UNDEBUG)
    else()
      target_compile_options(${test_target} PRIVATE -UNDEBUG)
    endif()
  endif()
endforeach()

# The longest tests start first, so ctest --parallel overlaps them instead of leaving one
# to run alone at the end (a fresh checkout has no timings of its own to go by). Seconds,
# roughly, on a CI runner.
foreach(long_test coverage_engine:37 cube_audio:25 audio:24 cube_saves:16 mowingman_banjo:11 collection_ui:11)
    string(REPLACE ":" ";" long_test "${long_test}")
    list(GET long_test 0 long_name)
    list(GET long_test 1 long_cost)
    if(TEST ${long_name})
        set_tests_properties(${long_name} PROPERTIES COST ${long_cost})
    endif()
endforeach()
