include("${CMAKE_CURRENT_LIST_DIR}/../firmware/cmake/openwatcom.cmake")
execute_process(COMMAND "${PYTHON}" -I "${CMAKE_CURRENT_LIST_DIR}/claude-icon.py" "${OUT}/claude.ico"
  COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND ${environment} wcl -q -bt=windows -ml -za99 -w4 -we -l=windows -fe=CLAUDE.EXE ${SOURCES}
  WORKING_DIRECTORY "${OUT}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND ${environment} wrc -q -bt=windows "-i=${CMAKE_CURRENT_LIST_DIR}" "-fo=${OUT}/claude.res" "${CMAKE_CURRENT_LIST_DIR}/claude.rc" CLAUDE.EXE
  WORKING_DIRECTORY "${OUT}" COMMAND_ERROR_IS_FATAL ANY)
