itch_add_tests(feed_tests LIBRARIES itch::core itch::gen ZLIB::ZLIB)
# The mutation tests use the same checks as the fuzz targets.
target_sources(feed_tests PRIVATE "${PROJECT_SOURCE_DIR}/fuzz/checks.cpp")
target_include_directories(feed_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
