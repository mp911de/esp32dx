include("${CMAKE_CURRENT_LIST_DIR}/../cmake/dependencies.cmake")
esp386_dependency(xwing)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
get_filename_component(build "${OUT}" DIRECTORY)
file(COPY "${xwing_FILE}/xwing-codes.json" DESTINATION "${OUT}")
foreach(disk RANGE 1 5)
  set(folder "${OUT}/source/disk${disk}")
  file(REMOVE_RECURSE "${folder}")
  execute_process(COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/xwing-unpack.py"
    "${xwing_FILE}/XWing_Disk${disk}.zip" "${folder}" COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/baseline.py"
    "${build}" --media-component game --source-folder "${folder}" --output "${OUT}/disk${disk}.img"
    COMMAND_ERROR_IS_FATAL ANY)
endforeach()
