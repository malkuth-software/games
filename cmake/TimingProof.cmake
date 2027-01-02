# Timing tests (CTest label `timing`): checks of wall time or cost, kept out of the
# default and design runs. They are registered only with GAMES_TIMING_TESTS=ON, and each
# runs through tools/timing_proof.py gate, which skips it (exit 77, the reason printed)
# while its unit's timing_proof.json records a pass for the same inputs. A timing check
# runs for a new game, or once the code it measures compiles differently.
#
#   games_timing_test(NAME <test> UNIT <folder from the root> [INPUTS <folders or files>...]
#                     [LABELS <more labels>...] COMMAND <program> [<argument>...]
#                     [PROPERTIES <ctest property> <value>...])
#
# UNIT holds the proof and is an input itself; INPUTS name the other folders and files the
# measured code compiles from. devkit.toml, harness.lock and the GUI.Forms commit the build
# linked (.ci/gui_forms-resolved.json) are always inputs.
if(COMMAND games_timing_test)
  return()
endif()
option(GAMES_TIMING_TESTS "Register the timing tests (label timing), gated by each unit's timing_proof.json" OFF)
get_filename_component(GAMES_TIMING_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
function(games_timing_test)
  cmake_parse_arguments(PARSE_ARGV 0 timing "" "NAME;UNIT" "INPUTS;LABELS;COMMAND;PROPERTIES")
  if(NOT GAMES_TIMING_TESTS)
    return()
  endif()
  if(NOT timing_NAME OR NOT timing_UNIT OR NOT timing_COMMAND)
    message(FATAL_ERROR "games_timing_test needs NAME, UNIT and COMMAND")
  endif()
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_test(NAME ${timing_NAME}
    COMMAND "${Python3_EXECUTABLE}" -B "${GAMES_TIMING_ROOT}/tools/timing_proof.py" gate --root "${GAMES_TIMING_ROOT}"
            --test ${timing_NAME} --unit ${timing_UNIT} --inputs ${timing_UNIT} ${timing_INPUTS} -- ${timing_COMMAND})
  set_tests_properties(${timing_NAME} PROPERTIES LABELS "timing;${timing_LABELS}" SKIP_RETURN_CODE 77 ${timing_PROPERTIES})
endfunction()
