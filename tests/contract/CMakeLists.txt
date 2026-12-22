itch_add_tests(contract_tests LIBRARIES itch::core)
target_compile_definitions(contract_tests PRIVATE
                           "ITCH_MANIFEST=\"${PROJECT_SOURCE_DIR}/vcpkg.json\"")
