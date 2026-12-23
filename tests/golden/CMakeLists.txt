# Scenarios with results worked out by hand. The tests here are never linked with the reader, the
# decoder or the books. The test of the made-up day runs the `itch` program from outside.
itch_add_tests(golden_tests LIBRARIES itch::gen yaml-cpp::yaml-cpp)
target_compile_definitions(golden_tests PRIVATE
                           "ITCH_GOLDEN_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")
target_compile_definitions(golden_tests PRIVATE "ITCH_PROGRAM=\"$<TARGET_FILE:itch>\"")
add_dependencies(golden_tests itch)
