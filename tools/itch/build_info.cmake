# Writes the commit that is being built into a header, and touches it only when that changes.
#   cmake -DSOURCE_DIR=<repo> -DOUTPUT=<header> -P build_info.cmake
execute_process(COMMAND git -C "${SOURCE_DIR}" rev-parse --short=12 HEAD
                OUTPUT_VARIABLE commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git -C "${SOURCE_DIR}" status --porcelain --untracked-files=no
                OUTPUT_VARIABLE changes ERROR_QUIET)
if(commit STREQUAL "")
  set(commit "unknown")
elseif(NOT changes STREQUAL "")
  string(APPEND commit " with uncommitted changes")
endif()
file(CONFIGURE OUTPUT "${OUTPUT}" CONTENT "#define ITCH_COMMIT \"${commit}\"\n")
