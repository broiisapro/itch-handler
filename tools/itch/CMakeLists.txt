# The commit is read on every build, so a benchmark never names an older one.
set(build_info "${CMAKE_CURRENT_BINARY_DIR}/generated/build_info.hpp")
add_custom_target(
  itch_build_info
  COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}" "-DOUTPUT=${build_info}" -P
          "${CMAKE_CURRENT_SOURCE_DIR}/build_info.cmake"
  BYPRODUCTS "${build_info}"
  VERBATIM)

# What the `itch` command does, as a library so the tests can call it.
add_library(itch_cli STATIC bench.cpp dump.cpp listen.cpp options.cpp report.cpp)
add_dependencies(itch_cli itch_build_info)
target_include_directories(itch_cli PUBLIC include PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(itch_cli PUBLIC itch::core CLI11::CLI11)

string(TOUPPER "${CMAKE_BUILD_TYPE}" build_type)
string(STRIP "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_${build_type}}" build_flags)
if(ITCH_SANITIZE)
  string(APPEND build_flags " -fsanitize=${ITCH_SANITIZE}")
endif()
target_compile_definitions(itch_cli PRIVATE "ITCH_BUILD_FLAGS=\"${CMAKE_BUILD_TYPE}: ${build_flags}\"")

add_executable(itch main.cpp)
target_link_libraries(itch PRIVATE itch_cli)
