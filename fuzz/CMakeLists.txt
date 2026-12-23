# Fuzz targets for libFuzzer, which comes with clang on Linux. Xcode's clang doesn't have it, so on
# a Mac only the mutation tests in tests/feed run the same checks. Use run.sh to fuzz.
include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_FLAGS "-fsanitize=fuzzer")
check_cxx_source_compiles("
  #include <cstddef>
  #include <cstdint>
  extern \"C\" int LLVMFuzzerTestOneInput(const std::uint8_t*, std::size_t) { return 0; }"
  ITCH_HAS_LIBFUZZER)
unset(CMAKE_REQUIRED_FLAGS)
if(NOT ITCH_HAS_LIBFUZZER)
  return()
endif()

add_executable(fuzz_seeds make_seeds.cpp)
target_include_directories(fuzz_seeds PRIVATE "${PROJECT_SOURCE_DIR}/tests/feed")
target_link_libraries(fuzz_seeds PRIVATE itch::gen ZLIB::ZLIB)

# The feed code is compiled into the targets instead of linked, so that libFuzzer sees which parts
# of it an input reaches.
file(GLOB feed_sources CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/src/feed/*.cpp")
foreach(target fuzz_decoder fuzz_reader)
  add_executable(${target} ${target}.cpp checks.cpp ${feed_sources})
  target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/tests/feed")
  target_link_libraries(${target} PRIVATE itch::headers itch::gen ZLIB::ZLIB
                                          zlib-ng::zlib Threads::Threads)
  target_compile_options(${target} PRIVATE -fsanitize=fuzzer)
  target_link_options(${target} PRIVATE -fsanitize=fuzzer)
endforeach()
