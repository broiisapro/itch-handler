find_package(Threads REQUIRED GLOBAL)

itch_add_sources()
target_link_libraries(itchcore PRIVATE ZLIB::ZLIB zlib-ng::zlib Threads::Threads)
