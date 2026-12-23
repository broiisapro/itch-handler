# Runs the cross check on one scenario and compares what it says with the crosses.csv worked out by
# hand: itchgen, itch replay, itchtools to-parquet, itchtools crosses. The last column of the
# tool's table, a sentence that gives the reason, is left out of the comparison.
#
#   cmake -DITCHGEN=... -DITCH=... -DUV=... -DPYTHON_PROJECT=... -DSCENARIO=... -DEXPECTED=...
#         -DWORK_DIR=... -P crosses.cmake

set(itchtools "${UV}" run --no-sync --project "${PYTHON_PROJECT}" itchtools)

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

function(run)
  execute_process(COMMAND ${ARGN} COMMAND_ERROR_IS_FATAL ANY)
endfunction()

run("${ITCHGEN}" --scenario "${SCENARIO}" --out "${WORK_DIR}/stream.itch.gz")
run("${ITCH}" replay "${WORK_DIR}/stream.itch.gz" --out "${WORK_DIR}/out")
run(${itchtools} to-parquet "${WORK_DIR}/out" "${WORK_DIR}/parquet")
run(${itchtools} crosses "${WORK_DIR}/parquet" "${WORK_DIR}/crosses.csv")

file(READ "${WORK_DIR}/crosses.csv" said)
string(REGEX REPLACE ",[^,\n]*\n" "\n" said "${said}")
file(READ "${EXPECTED}/crosses.csv" expected)
if(NOT said STREQUAL expected)
  message(FATAL_ERROR "not the expected crosses.\nExpected:\n${expected}\nGot:\n${said}")
endif()
