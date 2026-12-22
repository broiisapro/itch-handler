itch_add_tests(book_tests LIBRARIES itch::core itch::gen)
target_compile_definitions(book_tests PRIVATE
                           "ITCH_GOLDEN_DIR=\"${PROJECT_SOURCE_DIR}/tests/golden\"")
