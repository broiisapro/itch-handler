# Helpers for the CMakeLists.txt files below src/, tools/ and tests/.

include(GoogleTest)

# itch_add_part(<folder>)
# Adds the folder when it has a CMakeLists.txt. One that appears later is noticed by the next build.
function(itch_add_part folder)
  file(GLOB found CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${folder}/CMakeLists.txt")
  if(found)
    add_subdirectory("${folder}")
  endif()
endfunction()

# itch_add_parts(<folder>)
# The same for every folder directly inside <folder>, in alphabetical order.
function(itch_add_parts folder)
  file(GLOB lists CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${folder}/*/CMakeLists.txt")
  foreach(list IN LISTS lists)
    get_filename_component(part "${list}" DIRECTORY)
    add_subdirectory("${part}")
  endforeach()
endfunction()

# itch_add_sources()
# Adds every .cpp file in the calling folder to the itchcore library.
function(itch_add_sources)
  file(GLOB sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
  target_sources(itchcore PRIVATE ${sources})
endfunction()

# itch_add_tests(<name> [LIBRARIES <target>...])
# Builds every .cpp file in the calling folder into one GoogleTest program called <name>, and
# registers each test in it with CTest. It links only the shared headers unless told otherwise.
function(itch_add_tests name)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "LIBRARIES")
  file(GLOB sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
  add_executable(${name} ${sources})
  target_link_libraries(${name} PRIVATE itch::headers ${arg_LIBRARIES} GTest::gtest_main)
  gtest_discover_tests(${name} DISCOVERY_MODE PRE_TEST)
endfunction()
