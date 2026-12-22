itch_add_tests(cli_tests LIBRARIES itch_cli itch::gen)

# Every scenario with expected results, from itchgen to itchtools compare. It needs uv.
find_program(ITCH_UV uv)
if(NOT ITCH_UV)
  # CI must not pass with these left out. A failing test rather than a configure error, so that
  # jobs which build without running the tests don't need uv.
  if(DEFINED ENV{CI})
    add_test(NAME Scenarios.UvIsMissing COMMAND "${CMAKE_COMMAND}" -E false)
  else()
    message(WARNING "uv not found: the tests from itchgen to itchtools compare are left out")
  endif()
  return()
endif()

add_test(NAME Scenarios.PythonEnvironment
         COMMAND "${ITCH_UV}" sync --locked --project "${PROJECT_SOURCE_DIR}/py")
set_tests_properties(Scenarios.PythonEnvironment PROPERTIES FIXTURES_SETUP python)

# add_scenario_test(<test name> <scenario> [<cmake options>...])
function(add_scenario_test test scenario)
  set(golden "${PROJECT_SOURCE_DIR}/tests/golden")
  add_test(
    NAME "${test}"
    COMMAND
      "${CMAKE_COMMAND}" "-DITCHGEN=$<TARGET_FILE:itchgen>" "-DITCH=$<TARGET_FILE:itch>"
      "-DUV=${ITCH_UV}" "-DPYTHON_PROJECT=${PROJECT_SOURCE_DIR}/py"
      "-DSCENARIO=${golden}/${scenario}.yaml" "-DEXPECTED=${golden}/${scenario}.expected"
      "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/scenarios/${test}" ${ARGN} -P
      "${CMAKE_CURRENT_SOURCE_DIR}/scenario.cmake")
  set_tests_properties("${test}" PROPERTIES FIXTURES_REQUIRED python)
endfunction()

# A new folder of expected results is picked up by itself.
file(GLOB expected LIST_DIRECTORIES true CONFIGURE_DEPENDS
     "${PROJECT_SOURCE_DIR}/tests/golden/*.expected")
if(NOT expected)
  message(FATAL_ERROR "no expected results found in tests/golden")
endif()
foreach(folder IN LISTS expected)
  get_filename_component(scenario "${folder}" NAME_WLE)
  add_scenario_test("Scenarios.${scenario}" "${scenario}")
endforeach()
add_scenario_test(Scenarios.AChangedDigitIsNoticed replace_and_execute -DCHANGE_A_DIGIT=ON)
