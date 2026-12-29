set(GAMES_RUNTIME_ASSET_DIR "" CACHE PATH "Complete verified portable runtime assets")
if(NOT EXISTS "${GAMES_RUNTIME_ASSET_DIR}/audio/portable_manifest.json")
    message(FATAL_ERROR "Prepare portable assets and set GAMES_RUNTIME_ASSET_DIR to their directory")
endif()
add_library(game_audio_adapters STATIC ${GAMES_MODULE_AUDIO}
    src/audio_loader.cpp src/pcm_player.cpp src/scene_audio.cpp src/bar_music.cpp src/audio.cpp)
target_include_directories(game_audio_adapters PUBLIC src)
target_link_libraries(game_audio_adapters PUBLIC GUIForms::Audio game_paths music_core)
# An installed GUI.Forms has the loop transport as a target of its own.
if(TARGET GUIForms::AudioLoopTransport)
    target_link_libraries(game_audio_adapters PUBLIC GUIForms::AudioLoopTransport)
endif()
add_library(game_text_frames STATIC src/text_requests.cpp src/game_text.cpp)
target_include_directories(game_text_frames PUBLIC src)
target_link_libraries(game_text_frames PUBLIC GUIForms::TextMasks)
add_library(game_felt STATIC shared/felt/carpet.cpp shared/felt/image.cpp)
# The felt and drawn card backs every card table shares, made once per run (Koi-Koi too).
# Also the room's light on a card's face, baked offline (shared/cards/table_light.hpp), and
# the cards printed in it (card_print.hpp, card_press.hpp): their PNGs read with the ambient
# engine's inflater, on the paper engine's stock.
add_library(game_table_art STATIC shared/cards/table_art.cpp shared/cards/card_backs.cpp
            shared/cards/table_light.cpp shared/cards/table_light_bake.cpp
            shared/cards/card_print.cpp shared/cards/card_press.cpp)
target_include_directories(game_table_art PUBLIC shared PRIVATE shared/cards shared/felt)
target_link_libraries(game_table_art PUBLIC game_felt game_paths GUIForms::Application PRIVATE paper_core ambient_core)
# The shelf's wood (src/wood.cpp), in a library of its own so a game can stand its own
# shelf in it.
add_library(game_wood STATIC src/wood.cpp)
target_include_directories(game_wood PUBLIC src)
target_link_libraries(game_wood PUBLIC GUIForms::Application)
if(GAMES_MODULE_UI)
    add_library(vendor_game_ui STATIC ${GAMES_MODULE_UI})
    set(module_link_scope PUBLIC)
else()
    add_library(vendor_game_ui INTERFACE)
    set(module_link_scope INTERFACE)
endif()
target_link_libraries(vendor_game_ui ${module_link_scope} ${GAMES_MODULE_LIBRARIES}
    game_audio_adapters game_text_frames game_felt game_table_art game_wood GUIForms::Application)
target_compile_definitions(vendor_game_ui INTERFACE _USE_MATH_DEFINES)
add_library(game_ui ${GAMES_MODULE_SOURCES} "${GAMES_CATALOG_DIR}/game_registry.cpp" shared/cards/table.cpp shared/cards/dealer.cpp src/presentation.cpp shared/puzzles/puzzle_view.cpp shared/puzzles/gem_art.cpp src/collection.cpp
    games/sudoku/src/sudoku_view.cpp src/suite.cpp src/text_sprites.cpp src/shelf.cpp src/shelf_scene.cpp src/capsule.cpp src/capsule_title_face.cpp shared/puzzles/kitten.cpp
    src/help_book.cpp src/help_content.cpp src/card_remarks.cpp src/settings_sheet.cpp
    src/suite_model.cpp src/paper_sheet.cpp)
target_include_directories(game_ui PUBLIC src PRIVATE shared/felt)
# The capsule is a GUI.Forms composite: its class derives from the one the form compiler
# generates from controls/command-capsule.control. capsule.hpp includes the generated header,
# so every target that includes it (the tests) sees the generated directory.
gui_forms_add_control(game_ui controls/command-capsule.control CLASS CommandCapsuleControl NAMESPACE games)
# The shelf's scroll arrows are a composite too (owner ruling, 2026-12-04): ShelfArrow
# (src/shelf.hpp) derives from the class generated from controls/shelf-arrow.control, which
# tools/make_shelf_arrow.py writes from the candy outline.
gui_forms_add_control(game_ui controls/shelf-arrow.control CLASS ShelfArrowControl NAMESPACE games)
target_include_directories(game_ui PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/gui_forms_controls")
# The capsule title's app-loaded face (src/capsule_title_face.cpp) uses GUI.Forms' app-font
# API (claude/app-fonts); with the option off the bundled fallback draws it.
if(GAMES_GUI_FORMS_APP_FONTS)
    target_compile_definitions(game_ui PUBLIC GAMES_GUI_FORMS_APP_FONTS=1)
endif()
target_link_libraries(game_ui PUBLIC game_rules game_solver game_raster sudoku_generator vendor_game_ui paper_core
    ambient_core game_wood)
if(WIN32)
    target_link_libraries(game_ui PRIVATE shell32)
endif()
if(NOT MSVC)
    target_compile_options(game_ui PRIVATE -Wall -Wextra)
endif()
add_executable(games MACOSX_BUNDLE src/main.cpp src/dogfood.cpp)
if(WIN32)
    set_target_properties(games PROPERTIES WIN32_EXECUTABLE TRUE)
    # main() is the entry under the Windows GUI subsystem: cl's and clang's windows-msvc
    # drivers alike (clang on the own runtime is not MSVC to CMake but links with lld-link).
    if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC" OR CMAKE_CXX_COMPILER_TARGET MATCHES "windows-msvc")
        target_link_options(games PRIVATE "LINKER:/ENTRY:mainCRTStartup")
    endif()
endif()
target_link_libraries(games PRIVATE game_ui)
# The business card prints the version (src/main.cpp, gf::set_program_identity).
target_compile_definitions(games PRIVATE GAMES_VERSION="${PROJECT_VERSION}")
# The suite's window is forms/playsuite.form (its root the shell, an application type);
# its look is the theme package themes/playsuite, written by tools/make_theme.py.
set(GAMES_FORM_TYPES "collection,games::Collection,user_control,collection.hpp")
gui_forms_add_form(games forms/playsuite.form CLASS PlaySuiteWindow NAMESPACE games DERIVED
                   TYPES "${GAMES_FORM_TYPES}")
gui_forms_add_theme(games themes/playsuite FUNCTION playsuite_theme NAMESPACE games
                    FORMS forms/playsuite.form)
# PlaySuite's identity (GUI.Forms application identity) from the one icon
# image: on Windows the ICON, VERSIONINFO and manifest resources, on macOS
# the .icns and the Info.plist keys, on Linux the .desktop file and icon
# sizes, and the icon every window shows. Registers games_application_identity.
gui_forms_application_identity(games
    NAME "PlaySuite" ID com.malkuthsoft.playsuite VERSION "${PROJECT_VERSION}" VENDOR "Malkuthsoft"
    ICON assets/Games.png ICNS assets/Games.icns DESCRIPTION "Card and puzzle games" CATEGORIES "Game;CardGame;LogicGame;")
if(APPLE)
    set(games_resources "$<TARGET_BUNDLE_DIR:games>/Contents/Resources")
else()
    set(games_resources "$<TARGET_FILE_DIR:games>")
endif()
# GUI.Forms is one module (static archives linked into the program): no GUI.Forms library is
# copied beside the executable and no rpath points at one.
add_custom_command(TARGET games POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${GAMES_RUNTIME_ASSET_DIR}" "${games_resources}/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${GUIForms_FONT_DIR}" "${games_resources}/fonts"
    VERBATIM)
add_executable(ui_tests tests/ui_tests.cpp)
add_executable(puzzle_frame_tests tests/puzzle_frame_tests.cpp)
if("gems" IN_LIST GAMES_MODULE_IDS AND "untangle" IN_LIST GAMES_MODULE_IDS)
add_executable(puzzle_native_framebuffer_tests MACOSX_BUNDLE tests/puzzle_native_framebuffer_tests.cpp)
target_link_libraries(puzzle_native_framebuffer_tests PRIVATE game_ui)
if(APPLE)
    set(framebuffer_test_resources "$<TARGET_BUNDLE_DIR:puzzle_native_framebuffer_tests>/Contents/Resources")
else()
    set(framebuffer_test_resources "$<TARGET_FILE_DIR:puzzle_native_framebuffer_tests>")
endif()
add_custom_command(TARGET puzzle_native_framebuffer_tests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${GUIForms_FONT_DIR}" "${framebuffer_test_resources}/fonts")
if(UNIX AND NOT APPLE)
    find_program(GAMES_XVFB_RUN xvfb-run)
endif()
if(GAMES_XVFB_RUN)
    add_test(NAME puzzle_native_framebuffers COMMAND ${GAMES_XVFB_RUN} -a $<TARGET_FILE:puzzle_native_framebuffer_tests>)
else()
    add_test(NAME puzzle_native_framebuffers COMMAND $<TARGET_FILE:puzzle_native_framebuffer_tests>)
endif()
set_tests_properties(puzzle_native_framebuffers PROPERTIES TIMEOUT 120 ENVIRONMENT "GAMES_ASSET_DIR=${GAMES_RUNTIME_ASSET_DIR}")
endif()
target_link_libraries(puzzle_frame_tests PRIVATE game_ui)
add_test(NAME puzzle_frames COMMAND puzzle_frame_tests)
# The gems drawn through GUI.Forms' raster engine (shared/puzzles/gem_art.cpp).
add_executable(gem_art_tests tests/gem_art_tests.cpp)
target_link_libraries(gem_art_tests PRIVATE game_ui)
add_test(NAME gem_art COMMAND gem_art_tests)
set_tests_properties(puzzle_frames PROPERTIES ENVIRONMENT "GAMES_ASSET_DIR=${GAMES_RUNTIME_ASSET_DIR}")
# The Solitaire deal stepped frame by frame through the window's schedule (wakes, damage,
# where each card is drawn) against the deal's own sequence.
add_executable(solitaire_deal_tests tests/solitaire_deal_tests.cpp)
target_link_libraries(solitaire_deal_tests PRIVATE game_ui)
add_test(NAME solitaire_deal COMMAND solitaire_deal_tests)
set_tests_properties(solitaire_deal PROPERTIES TIMEOUT 60 ENVIRONMENT "GAMES_ASSET_DIR=${GAMES_RUNTIME_ASSET_DIR}")
# The same deal held to its wall-time budgets: the command's return and the frames' spacing
# (cmake/TimingProof.cmake). The deal runs on the whole shell, so the shell is its input.
set(games_deal_timing_inputs src shared games controls forms themes cmake CMakeLists.txt tests/test_paths.hpp)
games_timing_test(NAME solitaire_deal_timing UNIT games/solitaire INPUTS ${games_deal_timing_inputs} tests/solitaire_deal_tests.cpp
                  COMMAND $<TARGET_FILE:solitaire_deal_tests> timing
                  PROPERTIES TIMEOUT 60 ENVIRONMENT "GAMES_ASSET_DIR=${GAMES_RUNTIME_ASSET_DIR}")
# The same deal in PlaySuite's real AppKit window at backing scale 2: every presented draw's
# time, cost and damage from the host's draw trace, judged for gaps and per-card flights
# (exit 77 at another scale; PLAYSUITE_DEAL_CAPTURE_DIR saves frames of a second deal).
if(APPLE)
add_executable(solitaire_deal_native_probe MACOSX_BUNDLE tests/solitaire_deal_native_probe.mm)
target_link_libraries(solitaire_deal_native_probe PRIVATE game_ui "-framework AppKit")
gui_forms_add_form(solitaire_deal_native_probe forms/playsuite.form CLASS PlaySuiteWindow NAMESPACE games DERIVED
                   TYPES "${GAMES_FORM_TYPES}")
gui_forms_add_theme(solitaire_deal_native_probe themes/playsuite FUNCTION playsuite_theme NAMESPACE games
                    FORMS forms/playsuite.form)
add_custom_command(TARGET solitaire_deal_native_probe POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${GUIForms_FONT_DIR}"
            "$<TARGET_BUNDLE_DIR:solitaire_deal_native_probe>/Contents/Resources/fonts")
# A timing test (cmake/TimingProof.cmake): it judges the presented draws' spacing.
games_timing_test(NAME solitaire_deal_native UNIT games/solitaire
                  INPUTS ${games_deal_timing_inputs} tests/solitaire_deal_native_probe.mm LABELS native
                  COMMAND $<TARGET_FILE:solitaire_deal_native_probe>
                  PROPERTIES RUN_SERIAL TRUE TIMEOUT 60 ENVIRONMENT "GAMES_ASSET_DIR=${GAMES_RUNTIME_ASSET_DIR}")
endif()
if("fourpegs" IN_LIST GAMES_MODULE_IDS)
add_executable(fourpegs_pointer_tests tests/fourpegs_pointer_tests.cpp)
target_link_libraries(fourpegs_pointer_tests PRIVATE vendor_game_ui)
add_test(NAME fourpegs_pointer COMMAND fourpegs_pointer_tests)
set_tests_properties(fourpegs_pointer PROPERTIES ENVIRONMENT "GAMES_ASSET_DIR=${GAMES_RUNTIME_ASSET_DIR}")
endif()
target_link_libraries(ui_tests PRIVATE game_ui)
add_test(NAME ui_routing COMMAND ui_tests)
# The views' input on GUI.Forms' raisers (this branch, claude/conformance-raisers; the prep
# branch keeps the RoutedInput fallback): derived clicks and double clicks, suppressed clicks
# after a drag, keys bubbling to a view, and the drags on GUI.Forms' DragTracker.
add_executable(view_input_tests tests/view_input_tests.cpp)
target_link_libraries(view_input_tests PRIVATE game_ui)
add_test(NAME view_input COMMAND view_input_tests)
set_tests_properties(view_input PROPERTIES ENVIRONMENT "GAMES_ASSET_DIR=${GAMES_RUNTIME_ASSET_DIR}")
# A pacer-driven view (src/paced_frames.hpp) entering play from a title with no input keeps
# publishing while its frames are reported shown; unreported, it rests and resumes on a report.
add_executable(paced_frames_tests tests/paced_frames_tests.cpp)
target_include_directories(paced_frames_tests PRIVATE src)
target_link_libraries(paced_frames_tests PRIVATE GUIForms::Application)
add_test(NAME paced_frames COMMAND paced_frames_tests)
set_tests_properties(paced_frames PROPERTIES TIMEOUT 60)
set(collection_fixture_available TRUE)
foreach(required solitaire spider freecell hearts sudoku gems cube untangle atomprobe fourpegs switchbox solve eggy koikoi parrots liarsdice penthesheep zenconstruction)
    if(NOT required IN_LIST GAMES_MODULE_IDS)
        set(collection_fixture_available FALSE)
    endif()
endforeach()
if(collection_fixture_available)
add_executable(collection_ui_tests tests/collection_ui_tests.cpp)
target_link_libraries(collection_ui_tests PRIVATE game_ui)
add_test(NAME collection_ui COMMAND collection_ui_tests)
set_tests_properties(collection_ui PROPERTIES
    ENVIRONMENT "GAMES_ASSET_DIR=${GAMES_RUNTIME_ASSET_DIR}")
endif()
set_tests_properties(ui_routing PROPERTIES ENVIRONMENT "GAMES_ASSET_DIR=${GAMES_RUNTIME_ASSET_DIR}")
add_executable(audio_tests tests/audio_tests.cpp)
target_link_libraries(audio_tests PRIVATE GUIForms::Audio)
add_test(NAME audio COMMAND audio_tests "${GAMES_RUNTIME_ASSET_DIR}" ogg)
add_executable(audio_policy_tests tests/audio_policy_tests.cpp)
target_link_libraries(audio_policy_tests PRIVATE game_audio_adapters)
add_test(NAME audio_policy COMMAND audio_policy_tests)
if("fourpegs" IN_LIST GAMES_MODULE_IDS AND "liarsdice" IN_LIST GAMES_MODULE_IDS)
add_executable(bar_music_tests tests/bar_music_tests.cpp)
target_link_libraries(bar_music_tests PRIVATE game_audio_adapters)
add_test(NAME bar_music COMMAND bar_music_tests "${GAMES_RUNTIME_ASSET_DIR}")
endif()
add_executable(vendor_game_frame_tests tests/vendor_game_frame_tests.cpp)
foreach(game IN LISTS GAMES_NATIVE_FRAME_MODULES)
    target_compile_definitions(vendor_game_frame_tests PRIVATE GAMES_FRAME_${game})
endforeach()
target_link_libraries(vendor_game_frame_tests PRIVATE vendor_game_ui)
foreach(game IN LISTS GAMES_NATIVE_FRAME_MODULES)
    add_test(NAME ${game}_native_frames COMMAND vendor_game_frame_tests "${GAMES_RUNTIME_ASSET_DIR}" ${game})
    set_tests_properties(${game}_native_frames PROPERTIES TIMEOUT 45)
endforeach()
add_executable(raster_bench tools/raster_bench.cpp)
target_link_libraries(raster_bench PRIVATE game_ui)

# The shelf's scene: laying its layers into a frame and the buffers' ages (src/shelf_scene.cpp).
add_executable(shelf_scene_tests tests/shelf_scene_tests.cpp src/shelf_scene.cpp)
target_include_directories(shelf_scene_tests PRIVATE src)
add_test(NAME shelf_scene COMMAND shelf_scene_tests)
set_tests_properties(shelf_scene PROPERTIES TIMEOUT 60)
add_executable(shelf_help_tests tests/shelf_help_tests.cpp)
target_link_libraries(shelf_help_tests PRIVATE game_ui)
add_test(NAME shelf_help COMMAND shelf_help_tests)
set_tests_properties(shelf_help PROPERTIES ENVIRONMENT "GAMES_ASSET_DIR=${GAMES_RUNTIME_ASSET_DIR}")
# The theme package compiles with no finding, and the form window is made with the shell.
add_executable(playsuite_theme_tests tests/playsuite_theme_tests.cpp)
target_link_libraries(playsuite_theme_tests PRIVATE game_ui)
gui_forms_add_form(playsuite_theme_tests forms/playsuite.form CLASS PlaySuiteWindow NAMESPACE games DERIVED
                   TYPES "${GAMES_FORM_TYPES}")
gui_forms_add_theme(playsuite_theme_tests themes/playsuite FUNCTION playsuite_theme NAMESPACE games
                    FORMS forms/playsuite.form)
add_test(NAME playsuite_theme COMMAND playsuite_theme_tests)
set_tests_properties(playsuite_theme PROPERTIES ENVIRONMENT "GAMES_ASSET_DIR=${GAMES_RUNTIME_ASSET_DIR}")
# The capsule's glyphs and the shelf's arrows before and after they became GUI.Forms native,
# drawn windowless side by side; `native_capsule_capture_tests <directory>` writes the PNGs.
add_executable(native_capsule_capture_tests tests/native_capsule_capture_tests.cpp)
target_link_libraries(native_capsule_capture_tests PRIVATE game_ui)
gui_forms_add_theme(native_capsule_capture_tests themes/playsuite FUNCTION playsuite_theme NAMESPACE games
                    FORMS forms/playsuite.form)
add_test(NAME native_capsule_capture COMMAND native_capsule_capture_tests)
set_tests_properties(native_capsule_capture PROPERTIES ENVIRONMENT "GAMES_ASSET_DIR=${GAMES_RUNTIME_ASSET_DIR}")
# The held-key query the steering games read (games::key_held): focus, release, deactivation.
add_executable(held_keys_tests tests/held_keys_tests.cpp)
target_link_libraries(held_keys_tests PRIVATE game_ui)
add_test(NAME held_keys COMMAND held_keys_tests)
# The help book's business card: the held card's drawing and picking, and its remarks.
add_executable(business_card_tests tests/business_card_tests.cpp)
target_link_libraries(business_card_tests PRIVATE game_ui)
add_test(NAME business_card COMMAND business_card_tests)
add_executable(catalog_ui_tests tests/catalog_ui_tests.cpp)
target_link_libraries(catalog_ui_tests PRIVATE game_ui)
add_test(NAME catalog_ui COMMAND catalog_ui_tests)
set_tests_properties(catalog_ui PROPERTIES TIMEOUT 180 ENVIRONMENT "GAMES_ASSET_DIR=${GAMES_RUNTIME_ASSET_DIR}")
