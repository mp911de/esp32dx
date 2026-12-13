include("${CMAKE_CURRENT_LIST_DIR}/../cmake/openwatcom.cmake")
execute_process(COMMAND ${environment} wcl -q -bt=windows -ml -za99 -w4 -we -l=windows -fe=STEADY.EXE
    "${CMAKE_CURRENT_LIST_DIR}/claude-steady.c"
  WORKING_DIRECTORY "${OUT}" COMMAND_ERROR_IS_FATAL ANY)
