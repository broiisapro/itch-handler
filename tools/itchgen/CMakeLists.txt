# The maker of test streams. Tests in other folders link itch::gen.
add_library(itchgen_lib STATIC encode.cpp scenario.cpp writer.cpp)
add_library(itch::gen ALIAS itchgen_lib)
target_include_directories(itchgen_lib PUBLIC include)
target_link_libraries(itchgen_lib PUBLIC itch::headers PRIVATE ZLIB::ZLIB yaml-cpp::yaml-cpp)
