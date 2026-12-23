itch_add_sources()

# Sends a file over UDP, to try a listener on one machine.
add_executable(moldpub moldpub/main.cpp)
target_link_libraries(moldpub PRIVATE itch::core CLI11::CLI11)
