# The prebuilt GUI.Forms SDK every PlaySuite build links: the application
# (CMakeLists.txt) and the consumer checks (tests/portable_audio,
# tests/portable_text) alike.
#
# devkit.toml pins GUI.Forms (major and floors); the devkit harness
# (harness.lock, checked out at .devkit/) resolves the pin to one green build
# and unpacks its SDK at .sdk/gui-forms-sdk, and nothing of GUI.Forms is
# compiled here (apps inherit one tapeout). The harness's
# DevkitBuildGuard.cmake puts that SDK first on the package path, compiles
# through ccache with the environment the SDK was built in, and stops a
# configure or build that would compile GUI.Forms from source or miss the SDK,
# saying why; -DGUI_FORMS_DEVKIT_ALLOW_FULL_BUILD=ON builds anyway.
#
#   games_use_gui_forms_sdk(<component>...)
#       finds GUIForms at least devkit.toml's minimum with the components, all
#       required. Call gui_forms_devkit_build_guard() once every target exists.
#   games_use_stxlib_sdk()
#       the portable core's: finds only the STXlib the same SDK carries
#       (lib/cmake/stxlib), which the save layer and the generator are built on
#       (one source for STXlib, the SDK's; apps inherit one tapeout).
include_guard(GLOBAL)
get_filename_component(GAMES_SDK_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

# The SDK's setup both uses share: the devkit harness, the Windows runtime
# check, devkit.toml's floor (GAMES_GUI_FORMS_MINIMUM), the SDK first on the
# package path and the compile launcher.
macro(games_prepare_gui_forms_sdk)
  set(GUI_FORMS_DEVKIT_HARNESS_ROOT "" CACHE PATH
      "The devkit's harness directory, holding harness/cmake/DevkitBuildGuard.cmake")
  if(NOT GUI_FORMS_DEVKIT_HARNESS_ROOT)
    foreach(games_harness_candidate IN ITEMS "${GAMES_SDK_ROOT}/.devkit/harness"
                                             "${GAMES_SDK_ROOT}/../gui_forms_devkit/harness")
      if(EXISTS "${games_harness_candidate}/harness/cmake/DevkitBuildGuard.cmake")
        set(GUI_FORMS_DEVKIT_HARNESS_ROOT "${games_harness_candidate}" CACHE PATH
            "The devkit's harness directory, holding harness/cmake/DevkitBuildGuard.cmake" FORCE)
        break()
      endif()
    endforeach()
  endif()
  if(NOT EXISTS "${GUI_FORMS_DEVKIT_HARNESS_ROOT}/harness/cmake/DevkitBuildGuard.cmake")
    message(FATAL_ERROR "No devkit harness: check gui_forms_devkit out at .devkit/ at the commit harness.lock "
                        "pins, or set GUI_FORMS_DEVKIT_HARNESS_ROOT to a gui_forms_devkit's harness/ (docs/BUILDING.md)")
  endif()
  # Windows builds on STXlib's own runtime, as the SDK was built: GUI.Forms'
  # cmake/llvm-windows-msvc.cmake with GUI_FORMS_MSVC_RUNTIME=OWN and its three
  # locations (.github/actions/windows-own-runtime's cmake-options). Without OWN
  # every executable fails on duplicate std::exception symbols; stop here instead.
  if(CMAKE_CXX_COMPILER_TARGET MATCHES "windows-msvc" AND NOT GUI_FORMS_MSVC_RUNTIME STREQUAL "OWN")
    message(FATAL_ERROR "PlaySuite builds for ${CMAKE_CXX_COMPILER_TARGET} on STXlib's own runtime, as the "
                        "SDK was built: configure with -DGUI_FORMS_MSVC_RUNTIME=OWN and GUI_FORMS_OWN_RUNTIME_SOURCE, "
                        "GUI_FORMS_OWN_RUNTIME_PREFIX and GUI_FORMS_LIBCXX_PREFIX (GUI.Forms' tools/own_runtime.py "
                        "and tools/toolkit_configure.py toolchain)")
  endif()
  # The pin's version floor is what find_package's version means; the major bounds it.
  file(READ "${GAMES_SDK_ROOT}/devkit.toml" games_devkit_pin)
  if(NOT games_devkit_pin MATCHES "\nminimum = \"([0-9]+\\.[0-9]+\\.[0-9]+)\"")
    message(FATAL_ERROR "devkit.toml names no [gui_forms] minimum")
  endif()
  set(GAMES_GUI_FORMS_MINIMUM "${CMAKE_MATCH_1}")
  set(GUI_FORMS_DEVKIT_WORKSPACE "${GAMES_SDK_ROOT}" CACHE PATH
      "The workspace root: it holds .sdk/gui-forms-sdk, .ccache and .ci")
  include("${GUI_FORMS_DEVKIT_HARNESS_ROOT}/harness/cmake/DevkitBuildGuard.cmake")
  gui_forms_devkit_use_sdk()
  gui_forms_devkit_cache_launcher()
  # Keep the SDK's headers ahead of any other GUI.Forms on the system.
  set(CMAKE_NO_SYSTEM_FROM_IMPORTED ON)
endmacro()

macro(games_use_gui_forms_sdk)
  games_prepare_gui_forms_sdk()
  # The SDK carries the text masks (GUI.Forms' CI builds them into every SDK),
  # its fonts (GUIForms_FONT_DIR) and finds STXlib beside itself
  # (find_dependency(stxlib)).
  find_package(GUIForms ${GAMES_GUI_FORMS_MINIMUM} CONFIG REQUIRED COMPONENTS ${ARGN})
  message(STATUS "GUI.Forms: the prebuilt SDK ${GUIForms_DIR}")
endmacro()

macro(games_use_stxlib_sdk)
  games_prepare_gui_forms_sdk()
  find_package(stxlib CONFIG REQUIRED)
  message(STATUS "STXlib: the prebuilt SDK's ${stxlib_DIR}")
endmacro()
