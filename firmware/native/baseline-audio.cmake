include("${CMAKE_CURRENT_LIST_DIR}/../cmake/dependencies.cmake")
set(CMAKE_BINARY_DIR "${ESP386_CACHE}/openwatcom")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}" "${OUT}")
file(LOCK "${CMAKE_BINARY_DIR}/extract.lock" GUARD PROCESS TIMEOUT 900)
esp386_dependency(openwatcom)
file(LOCK "${CMAKE_BINARY_DIR}/extract.lock" RELEASE)
cmake_host_system_information(RESULT platform QUERY OS_PLATFORM)
if(platform STREQUAL "arm64")
  set(host armo64)
else()
  set(host bino64)
endif()
set(watcom "${openwatcom_SOURCE_DIR}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "WATCOM=${watcom}" "INCLUDE=${watcom}/h:${watcom}/h/win"
    "PATH=${watcom}/${host}:$ENV{PATH}" wcl -q -bt=windows -ml -za99 -w4 -we -l=windows
    -fe=BASEAUD.EXE "${CMAKE_CURRENT_LIST_DIR}/baseline-audio.c" mmsystem.lib
  WORKING_DIRECTORY "${OUT}" COMMAND_ERROR_IS_FATAL ANY)
