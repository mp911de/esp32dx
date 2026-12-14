include("${CMAKE_CURRENT_LIST_DIR}/../cmake/dependencies.cmake")
esp386_dependency(${GAME})
set(options "")
if(KIND STREQUAL "disk")
  string(TOUPPER "${GAME}" directory)
  list(APPEND options --base-image "${DOS}" --directory "${directory}")
elseif(NOT KIND STREQUAL "floppy")
  message(FATAL_ERROR "KIND must be floppy or disk, not ${KIND}")
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
execute_process(COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/baseline.py"
  "${BUILD}" --media-component game --source-folder "${${GAME}_FILE}" --output "${OUT}" ${options}
  COMMAND_ERROR_IS_FATAL ANY)
