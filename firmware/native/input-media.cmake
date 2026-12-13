set(input_media "${CMAKE_BINARY_DIR}/input")
file(MAKE_DIRECTORY "${input_media}")
add_custom_command(OUTPUT "${input_media}/probe.img"
  COMMAND "${NASM_EXECUTABLE}" -f bin -i "${CMAKE_CURRENT_SOURCE_DIR}/"
          -o "${input_media}/probe.img" "${CMAKE_CURRENT_SOURCE_DIR}/input-probe.asm"
  DEPENDS input-probe.asm probe.inc VERBATIM)
add_custom_target(input-media ALL DEPENDS "${input_media}/probe.img" input-test)

file(CONFIGURE OUTPUT "${input_media}/mouse-floppy.cmake" CONTENT [=[
execute_process(COMMAND "@Python3_EXECUTABLE@" -I "@CMAKE_CURRENT_SOURCE_DIR@/baseline.py"
  "@CMAKE_BINARY_DIR@" --media-component mouse --output "@input_media@/mouse.img"
  COMMAND_ERROR_IS_FATAL ANY)
]=] @ONLY)
add_custom_target(input-mouse-media
  COMMAND "${CMAKE_COMMAND}" -P "${input_media}/mouse-floppy.cmake"
  DEPENDS baseline-image VERBATIM)
