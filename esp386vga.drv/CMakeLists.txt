cmake_minimum_required(VERSION 3.25)
project(esp386vga.drv NONE)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(tools "${CMAKE_CURRENT_SOURCE_DIR}/../firmware/cmake")
set(DISPLAY_KIT "${CMAKE_CURRENT_SOURCE_DIR}/../software/win16ddk-3.1/WIN16DDK/286/DISPLAY/8PLANE/V7VGA/RES96"
    CACHE PATH "Folder of the Windows 3.1 driver kit with the 96 dpi cursors, icons and bitmaps")
if(NOT EXISTS "${DISPLAY_KIT}/NORMAL.CUR")
    message(FATAL_ERROR "DISPLAY_KIT=${DISPLAY_KIT} has no NORMAL.CUR: point it at the kit's 96 dpi display resources")
endif()
add_custom_command(OUTPUT ESP386VG.DRV
    COMMAND "${CMAKE_COMMAND}" "-DOUT=${CMAKE_CURRENT_BINARY_DIR}" "-DPYTHON=${Python3_EXECUTABLE}"
        "-DKIT=${DISPLAY_KIT}" -P "${CMAKE_CURRENT_SOURCE_DIR}/compile.cmake"
    DEPENDS driver.asm display.lnk display.rc resources.py compile.cmake
        "${tools}/openwatcom.cmake" "${tools}/dependencies.cmake" "${tools}/dependencies.json"
    VERBATIM)
configure_file(oemsetup.inf OEMSETUP.INF @ONLY NEWLINE_STYLE CRLF)
add_custom_target(esp386vga.drv ALL DEPENDS ESP386VG.DRV)
