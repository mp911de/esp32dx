cmake_minimum_required(VERSION 3.25)
project(claude-win311 NONE)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(tools "${CMAKE_CURRENT_SOURCE_DIR}/../firmware/cmake")
file(GLOB sources CONFIGURE_DEPENDS "*.c")
file(GLOB headers CONFIGURE_DEPENDS "*.h")
configure_file(CLAUDE.INI CLAUDE.INI @ONLY NEWLINE_STYLE CRLF)
add_custom_command(OUTPUT CLAUDE.EXE
    COMMAND "${CMAKE_COMMAND}" "-DOUT=${CMAKE_CURRENT_BINARY_DIR}" "-DPYTHON=${Python3_EXECUTABLE}"
        "-DSOURCES=${sources}" -P "${CMAKE_CURRENT_SOURCE_DIR}/compile.cmake"
    DEPENDS ${sources} ${headers} claude.rc claude-icon.py compile.cmake
        "${tools}/openwatcom.cmake" "${tools}/dependencies.cmake" "${tools}/dependencies.json"
    VERBATIM)
add_custom_target(claude-win311 ALL DEPENDS CLAUDE.EXE)
