# Scenarios with results worked out by hand. The tests here are never linked with the reader, the
# decoder or the books. The test of the made-up day runs the `itch` program from outside.
itch_add_tests(golden_tests LIBRARIES itch::gen yaml-cpp::yaml-cpp)
target_compile_definitions(golden_tests PRIVATE
                           "ITCH_GOLDEN_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")
target_compile_definitions(golden_tests PRIVATE "ITCH_PROGRAM=\"$<TARGET_FILE:itch>\"")
add_dependencies(golden_tests itch)

# Scenarios that also say what the cross check must find, in <name>.expected/crosses.csv. The check
# is part of the Python tools, so these need uv. tests/cli sets up its environment, and fails on CI
# when uv is missing.
find_program(ITCH_UV uv)
if(ITCH_UV)
  file(GLOB crosses CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.expected/crosses.csv")
  foreach(file IN LISTS crosses)
    get_filename_component(folder "${file}" DIRECTORY)
    get_filename_component(scenario "${folder}" NAME_WLE)
    add_test(
      NAME "Crosses.${scenario}"
      COMMAND
        "${CMAKE_COMMAND}" "-DITCHGEN=$<TARGET_FILE:itchgen>" "-DITCH=$<TARGET_FILE:itch>"
        "-DUV=${ITCH_UV}" "-DPYTHON_PROJECT=${PROJECT_SOURCE_DIR}/py"
        "-DSCENARIO=${CMAKE_CURRENT_SOURCE_DIR}/${scenario}.yaml" "-DEXPECTED=${folder}"
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/crosses/${scenario}" -P
        "${CMAKE_CURRENT_SOURCE_DIR}/crosses.cmake")
    set_tests_properties("Crosses.${scenario}" PROPERTIES FIXTURES_REQUIRED python)
  endforeach()
endif()

# Packets typed by hand, for the network code.
target_compile_definitions(golden_tests PRIVATE "ITCH_DATA_DIR=\"${PROJECT_SOURCE_DIR}/tests/data\"")
