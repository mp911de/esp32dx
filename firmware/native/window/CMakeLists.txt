find_program(SDL2_CONFIG sdl2-config NO_CACHE NO_CMAKE_SYSTEM_PATH)
if(NOT SDL2_CONFIG)
  add_custom_target(esp386dx-window
    COMMAND "${CMAKE_COMMAND}" -E echo "esp386dx-window needs sdl2-config. Install it with: cmake --workflow --preset build-deps"
    COMMAND "${CMAKE_COMMAND}" -E false VERBATIM)
  return()
endif()
execute_process(COMMAND "${SDL2_CONFIG}" --cflags OUTPUT_VARIABLE sdl_cflags OUTPUT_STRIP_TRAILING_WHITESPACE
  COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${SDL2_CONFIG}" --libs OUTPUT_VARIABLE sdl_libs OUTPUT_STRIP_TRAILING_WHITESPACE
  COMMAND_ERROR_IS_FATAL ANY)
separate_arguments(sdl_cflags UNIX_COMMAND "${sdl_cflags}")
separate_arguments(sdl_libs UNIX_COMMAND "${sdl_libs}")
add_executable(esp386dx-window EXCLUDE_FROM_ALL window.c)
target_compile_options(esp386dx-window PRIVATE -Wall -Wextra -Werror -pedantic ${sdl_cflags})
target_link_libraries(esp386dx-window PRIVATE native_host tiny386_fast ${sdl_libs})
add_dependencies(esp386dx-window native-media)
