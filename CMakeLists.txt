cmake_minimum_required(VERSION 3.28)

project(itch-handler VERSION 0.1.0 LANGUAGES CXX)

option(ITCH_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
set(ITCH_SANITIZE "" CACHE STRING "Sanitizers for every target, for example address,undefined")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# Programs land in build/<preset>/, whichever folder defines them.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -Wconversion)
if(ITCH_WARNINGS_AS_ERRORS)
  add_compile_options(-Werror)
endif()
if(ITCH_SANITIZE)
  add_compile_options("-fsanitize=${ITCH_SANITIZE}" -fno-sanitize-recover=all
                      -fno-omit-frame-pointer)
  add_link_options("-fsanitize=${ITCH_SANITIZE}")
  # Some tests replace operator new to count allocations. On Linux, clang's own thread checker does
  # the same in its static runtime, and then nothing links. The shared one can be replaced.
  if(ITCH_SANITIZE STREQUAL "thread" AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -print-runtime-dir
                    OUTPUT_VARIABLE runtime_dir OUTPUT_STRIP_TRAILING_WHITESPACE)
    add_link_options(-shared-libsan "-Wl,-rpath,${runtime_dir}")
  endif()
endif()

# Found here once, so every folder below can link them.
find_package(ZLIB REQUIRED)
find_package(zlib-ng CONFIG REQUIRED)     # zlib-ng::zlib
find_package(libdeflate CONFIG REQUIRED)  # libdeflate::libdeflate_static
find_package(yaml-cpp CONFIG REQUIRED)
find_package(CLI11 CONFIG REQUIRED)
find_package(GTest CONFIG REQUIRED)
find_package(benchmark CONFIG REQUIRED)

include(CTest)
include(cmake/ItchTargets.cmake)

# The shared headers without any compiled code, for targets that must not link the library.
add_library(itch_headers INTERFACE)
add_library(itch::headers ALIAS itch_headers)
target_include_directories(itch_headers INTERFACE "${PROJECT_SOURCE_DIR}/include")

# The library. Each folder in src/ adds its own sources and dependencies to it.
configure_file(cmake/version.cpp.in "${PROJECT_BINARY_DIR}/generated/version.cpp" @ONLY)
add_library(itchcore STATIC "${PROJECT_BINARY_DIR}/generated/version.cpp")
add_library(itch::core ALIAS itchcore)
target_link_libraries(itchcore PUBLIC itch::headers)

# Every src/<part>, tools/<part> and tests/<part> with a CMakeLists.txt joins the build by itself.
itch_add_parts(src)
itch_add_parts(tools)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
itch_add_part(bench)
itch_add_part(fuzz)
