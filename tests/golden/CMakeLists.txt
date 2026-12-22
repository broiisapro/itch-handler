# Scenarios with results worked out by hand. The tests here never use the reader, the decoder or
# the books.
itch_add_tests(golden_tests LIBRARIES itch::gen yaml-cpp::yaml-cpp)
target_compile_definitions(golden_tests PRIVATE
                           "ITCH_GOLDEN_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")
