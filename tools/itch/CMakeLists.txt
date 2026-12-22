# What the `itch` command does, as a library so the tests can call it.
add_library(itch_cli STATIC options.cpp report.cpp)
target_include_directories(itch_cli PUBLIC include)
target_link_libraries(itch_cli PUBLIC itch::core CLI11::CLI11)

add_executable(itch main.cpp)
target_link_libraries(itch PRIVATE itch_cli)
