itch_add_tests(net_tests LIBRARIES itch::core itch::gen yaml-cpp::yaml-cpp)
target_compile_definitions(net_tests PRIVATE "ITCH_DATA_DIR=\"${PROJECT_SOURCE_DIR}/tests/data\"")
