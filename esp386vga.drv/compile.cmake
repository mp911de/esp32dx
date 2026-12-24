include("${CMAKE_CURRENT_LIST_DIR}/../firmware/cmake/openwatcom.cmake")
execute_process(COMMAND "${PYTHON}" -I "${CMAKE_CURRENT_LIST_DIR}/resources.py" "${OUT}"
  COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND ${environment} wasm -q -w4 -we "-fo=${OUT}/driver.obj" "${CMAKE_CURRENT_LIST_DIR}/driver.asm"
  WORKING_DIRECTORY "${OUT}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND ${environment} wlink option quiet "@${CMAKE_CURRENT_LIST_DIR}/display.lnk"
  WORKING_DIRECTORY "${OUT}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND ${environment} wrc -q -bt=windows "-i=${KIT}" "-i=${OUT}" "-fo=${OUT}/display.res"
    "${CMAKE_CURRENT_LIST_DIR}/display.rc" ESP386VG.DRV
  WORKING_DIRECTORY "${OUT}" COMMAND_ERROR_IS_FATAL ANY)
