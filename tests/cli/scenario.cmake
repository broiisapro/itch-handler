# Takes one scenario through the whole chain and compares the result with the one worked out by
# hand: itchgen, itch replay, itchtools to-parquet, itchtools compare.
#
#   cmake -DITCHGEN=... -DITCH=... -DUV=... -DPYTHON_PROJECT=... -DSCENARIO=... -DEXPECTED=...
#         -DWORK_DIR=... [-DCHANGE_A_DIGIT=ON] -P scenario.cmake
#
# With CHANGE_A_DIGIT, one digit of a copy of the expected quotes is changed first, and the
# comparison has to notice.

set(itchtools "${UV}" run --no-sync --project "${PYTHON_PROJECT}" itchtools)

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

function(run)
  execute_process(COMMAND ${ARGN} COMMAND_ERROR_IS_FATAL ANY)
endfunction()

run("${ITCHGEN}" --scenario "${SCENARIO}" --out "${WORK_DIR}/stream.itch.gz")
run("${ITCH}" replay "${WORK_DIR}/stream.itch.gz" --out "${WORK_DIR}/out")
run(${itchtools} to-parquet "${WORK_DIR}/out" "${WORK_DIR}/parquet")

if(CHANGE_A_DIGIT)
  file(COPY "${EXPECTED}/" DESTINATION "${WORK_DIR}/expected")
  set(EXPECTED "${WORK_DIR}/expected")
  file(READ "${EXPECTED}/tob.csv" quotes)
  # The first digit of the first row of quotes, the one after the header.
  string(FIND "${quotes}" "\n" end_of_header)
  math(EXPR at "${end_of_header} + 1")
  math(EXPR rest "${at} + 1")
  string(SUBSTRING "${quotes}" 0 ${at} before)
  string(SUBSTRING "${quotes}" ${at} 1 digit)
  string(SUBSTRING "${quotes}" ${rest} -1 after)
  math(EXPR digit "(${digit} + 1) % 10")
  file(WRITE "${EXPECTED}/tob.csv" "${before}${digit}${after}")
endif()

execute_process(
  COMMAND ${itchtools} compare "${WORK_DIR}/parquet" "${EXPECTED}"
  OUTPUT_VARIABLE said
  RESULT_VARIABLE code)
message("${said}")

if(CHANGE_A_DIGIT)
  if(NOT code EQUAL 1 OR NOT said MATCHES "tob.csv line 2, ts")
    message(FATAL_ERROR "a changed digit went unnoticed (exit code ${code})")
  endif()
elseif(NOT code EQUAL 0 OR NOT said STREQUAL "identical\n")
  message(FATAL_ERROR "not the expected result (exit code ${code})")
endif()
