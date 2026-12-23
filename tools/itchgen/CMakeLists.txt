# The maker of test streams: the itchgen command, and itch::gen for tests in other folders.
add_library(itchgen_lib STATIC cli.cpp day.cpp encode.cpp random.cpp scenario.cpp writer.cpp)
add_library(itch::gen ALIAS itchgen_lib)
target_include_directories(itchgen_lib PUBLIC include)
target_link_libraries(itchgen_lib PUBLIC itch::headers
                      PRIVATE ZLIB::ZLIB yaml-cpp::yaml-cpp CLI11::CLI11)

add_executable(itchgen main.cpp)
target_link_libraries(itchgen PRIVATE itch::gen)
