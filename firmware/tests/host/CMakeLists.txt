cmake_minimum_required(VERSION 3.22)
project(esp386dx-host C)
enable_testing()

get_filename_component(FIRMWARE "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

set(panel_test "${FIRMWARE}/native/panel-test")
set(display "${FIRMWARE}/components/display")
add_executable(panel-original "${display}/board-panel.c" "${display}/panel-modes.c")
add_executable(panel-alternate "${display}/alternate/panel.c" "${display}/alternate/program.c" "${display}/panel-data.c")
target_compile_definitions(panel-alternate PRIVATE CONFIG_ESP386_DISPLAY_ALTERNATE_PANEL=1)
foreach(driver original alternate)
    target_sources(panel-${driver} PRIVATE "${panel_test}/panel-test.c")
    target_include_directories(panel-${driver} PRIVATE "${panel_test}" "${display}" "${FIRMWARE}/components/framebuffer")
    target_compile_options(panel-${driver} PRIVATE -Wall -Wextra -Werror -UNDEBUG)
    add_test(NAME panel.${driver} COMMAND panel-${driver} "${CMAKE_BINARY_DIR}/panel-${driver}.txt")
    set_tests_properties(panel.${driver} PROPERTIES FIXTURES_SETUP panel)
endforeach()
add_test(NAME panel.same COMMAND "${CMAKE_COMMAND}" -E compare_files
    "${CMAKE_BINARY_DIR}/panel-original.txt" "${CMAKE_BINARY_DIR}/panel-alternate.txt")
set_tests_properties(panel.same PROPERTIES FIXTURES_REQUIRED panel)

set(fatfs "$ENV{IDF_PATH}/components/fatfs")
set(card_test "${FIRMWARE}/native/card-test")
add_library(card-fatfs STATIC "${fatfs}/src/ff.c" "${fatfs}/src/ffunicode.c" "${fatfs}/diskio/diskio.c"
    "${fatfs}/diskio/diskio_sdmmc.c" "${fatfs}/port/linux/ffsystem.c")
target_include_directories(card-fatfs PUBLIC "${card_test}" "${fatfs}/src" "${fatfs}/diskio")
target_compile_options(card-fatfs PRIVATE -w)
add_executable(card-test "${card_test}/card-test.c" "${FIRMWARE}/components/storage/storage.c"
    "${FIRMWARE}/components/storage/storage-idf.c")
target_include_directories(card-test PRIVATE "${FIRMWARE}/components/storage")
target_compile_definitions(card-test PRIVATE STORAGE_DEVICE)
target_compile_options(card-test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
target_link_libraries(card-test PRIVATE card-fatfs)
add_test(NAME storage.card COMMAND card-test)

add_test(NAME firmware.includes
        COMMAND "${CMAKE_COMMAND}" "-DFIRMWARE=${FIRMWARE}" -P "${CMAKE_CURRENT_LIST_DIR}/includes.cmake")
set_tests_properties(firmware.includes PROPERTIES LABELS firmware)

include(lint.cmake)

add_test(NAME docs.paths COMMAND "${FIRMWARE}/../tools/check-docs.py")
set_tests_properties(docs.paths PROPERTIES LABELS docs)

add_test(NAME claims.unit COMMAND python3 -B -I "${CMAKE_CURRENT_LIST_DIR}/claims-test.py")

add_test(NAME edx.unit COMMAND python3 -B -m unittest discover -s tests
        WORKING_DIRECTORY "${FIRMWARE}/../edx")
