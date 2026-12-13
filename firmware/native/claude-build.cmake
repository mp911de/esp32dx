set(CLAUDE_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../../claude-win311")
set(CLAUDE_OUT "${CMAKE_BINARY_DIR}/claude")
set(claude_checks -Wall -Wextra -Werror -pedantic -fsanitize=address,undefined -fno-sanitize-recover=all)
foreach(test IN ITEMS chat session)
  add_executable(claude-${test}-test claude-${test}-test.c "${CLAUDE_SOURCE}/chat.c")
  target_include_directories(claude-${test}-test PRIVATE "${CLAUDE_SOURCE}")
  target_compile_options(claude-${test}-test PRIVATE ${claude_checks})
  target_link_options(claude-${test}-test PRIVATE -fsanitize=address,undefined)
endforeach()
target_sources(claude-chat-test PRIVATE "${CLAUDE_SOURCE}/http.c")
target_sources(claude-session-test PRIVATE "${CLAUDE_SOURCE}/session.c")

add_custom_command(OUTPUT "${CLAUDE_OUT}/STEADY.EXE"
  COMMAND "${CMAKE_COMMAND}" "-DOUT=${CLAUDE_OUT}" -P "${CMAKE_CURRENT_SOURCE_DIR}/claude-steady.cmake"
  DEPENDS claude-steady.cmake claude-steady.c ../cmake/openwatcom.cmake "${ESP386_DEPENDENCIES}" VERBATIM)
add_custom_target(claude-media
  COMMAND "${CMAKE_COMMAND}" --workflow --preset claude-win311
  COMMAND "${Python3_EXECUTABLE}" -c "import sys; f=open(sys.argv[1], 'wb'); f.truncate(1474560); f.close()"
    "${CLAUDE_OUT}/blank.img"
  COMMAND /sbin/newfs_msdos -f 1440 -I 0x20000101 -v CLAUDE "${CLAUDE_OUT}/blank.img"
  COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/claude-media.py" "${CLAUDE_OUT}/blank.img"
    build/CLAUDE.EXE build/CLAUDE.INI "${CLAUDE_OUT}/STEADY.EXE" "${CLAUDE_OUT}/claude.img"
  WORKING_DIRECTORY "${CLAUDE_SOURCE}"
  BYPRODUCTS "${CLAUDE_OUT}/blank.img" "${CLAUDE_OUT}/claude.img"
  DEPENDS "${CLAUDE_OUT}/STEADY.EXE" VERBATIM)

target_sources(esp386dx-native PRIVATE claude-gateway.c)
