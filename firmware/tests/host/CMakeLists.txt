cmake_minimum_required(VERSION 3.22)
project(esp386dx-host C)
enable_testing()

get_filename_component(FIRMWARE "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

set(idf "$ENV{IDF_PATH}/components")
set(card_headers "${CMAKE_BINARY_DIR}/card-headers")
foreach(header sdkconfig.h esp_log.h driver/sdspi_host.h freertos/FreeRTOS.h freertos/semphr.h freertos/task.h)
    file(CONFIGURE OUTPUT "${card_headers}/${header}" CONTENT "#include \"${FIRMWARE}/native/card-test.h\"\n")
endforeach()
add_library(card-fatfs STATIC "${idf}/fatfs/src/ff.c" "${idf}/fatfs/src/ffunicode.c" "${idf}/fatfs/diskio/diskio.c"
    "${idf}/fatfs/diskio/diskio_sdmmc.c" "${idf}/fatfs/port/linux/ffsystem.c")
target_include_directories(card-fatfs SYSTEM PUBLIC "${card_headers}" "${idf}/fatfs/src" "${idf}/fatfs/diskio"
    "${idf}/fatfs/vfs" "${idf}/esp_common/include" "${idf}/sdmmc/include" "${idf}/esp_hal_sd/include"
    "${idf}/esp_blockdev/include" "${idf}/soc/esp32p4/include" "${idf}/soc/include" "${idf}/hal/include"
    "${idf}/esp_driver_sdmmc/legacy/include" "${idf}/esp_driver_sdmmc/include" "${idf}/esp_driver_sd_intf/include"
    "${idf}/wear_levelling/include" "${idf}/esp_partition/include" "${idf}/esp_driver_gpio/include"
    "${idf}/esp_hal_gpio/include" "${idf}/esp_hal_gpio/esp32p4/include" "${idf}/esp_hw_support/include"
    "${idf}/esp_hw_support/etm/include" "${idf}/esp_rom/include")
target_compile_options(card-fatfs PUBLIC -include "${FIRMWARE}/native/card-test.h" PRIVATE -w)
add_executable(card-test "${FIRMWARE}/native/card-test.c" "${FIRMWARE}/components/storage/storage.c"
    "${FIRMWARE}/components/storage/storage-idf.c")
target_include_directories(card-test PRIVATE "${FIRMWARE}/components/storage")
target_compile_definitions(card-test PRIVATE STORAGE_DEVICE)
target_compile_options(card-test PRIVATE -Wall -Wextra -Werror -Wno-unused-parameter -UNDEBUG)
target_link_libraries(card-test PRIVATE card-fatfs)
add_test(NAME storage.card COMMAND card-test)

add_executable(usb-devices-test "${FIRMWARE}/native/usb-devices-test.c" "${FIRMWARE}/components/input/usb-devices.c")
target_include_directories(usb-devices-test PRIVATE "${FIRMWARE}/components/input/include")
target_compile_options(usb-devices-test PRIVATE -Wall -Wextra -Werror -pedantic)
add_test(NAME input.usb-devices COMMAND usb-devices-test)

set(wifi_headers "${CMAKE_BINARY_DIR}/wifi-headers")
foreach(header esp_attr.h esp_err.h esp_event.h esp_hosted_event.h esp_log.h esp_mac.h esp_netif.h esp_task.h esp_wifi.h
        freertos/FreeRTOS.h freertos/semphr.h freertos/task.h lwip/sockets.h)
    file(CONFIGURE OUTPUT "${wifi_headers}/${header}" CONTENT "#include \"${FIRMWARE}/native/wifi-test.h\"\n")
endforeach()
add_executable(wifi-test "${FIRMWARE}/native/wifi-test.c" "${FIRMWARE}/components/network/wifi/wifi.c")
target_include_directories(wifi-test PRIVATE "${FIRMWARE}/components/network" "${FIRMWARE}/components/network/include"
    "${FIRMWARE}/components/runtime")
target_include_directories(wifi-test SYSTEM PRIVATE "${wifi_headers}")
target_compile_options(wifi-test PRIVATE -Wall -Wextra -Werror -Wno-unused-parameter)
foreach(early status scan join forget)
    add_test(NAME wifi.early-${early} COMMAND wifi-test ${early})
endforeach()

include("${FIRMWARE}/cmake/dependencies.cmake")
esp386_dependency(esp_hosted)
file(READ "${esp_hosted_SOURCE_DIR}/coprocessor/eh_cp_core/src/eh_cp_core.c" radio_core)
string(FIND "${radio_core}" "#define SLAVE_RESET_MIN_PULSE_US" handler_start)
string(FIND "${radio_core}" "static void register_reset_pin" handler_end)
if(handler_start LESS 0 OR handler_end LESS handler_start)
    message(FATAL_ERROR "The reset pin handler of esp_hosted has moved")
endif()
math(EXPR handler_length "${handler_end} - ${handler_start}")
string(SUBSTRING "${radio_core}" ${handler_start} ${handler_length} handler)
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/radio-reset/radio-reset-handler.h" CONTENT "${handler}" @ONLY)
add_executable(radio-reset-test "${FIRMWARE}/native/radio-reset-test.c")
target_include_directories(radio-reset-test PRIVATE "${CMAKE_BINARY_DIR}/radio-reset")
target_compile_options(radio-reset-test PRIVATE -Wall -Wextra -Werror -Wno-unused-parameter)
add_test(NAME radio.reset COMMAND radio-reset-test)

add_test(NAME firmware.includes
        COMMAND "${CMAKE_COMMAND}" "-DFIRMWARE=${FIRMWARE}" -P "${CMAKE_CURRENT_LIST_DIR}/includes.cmake")
set_tests_properties(firmware.includes PROPERTIES LABELS firmware)

include(lint.cmake)

add_test(NAME docs.paths COMMAND "${FIRMWARE}/../tools/check-docs.py")
add_test(NAME guard.unit COMMAND python3 -B "${FIRMWARE}/../tools/test_guard.py")
add_test(NAME hook-stop.unit COMMAND python3 -B "${FIRMWARE}/../tools/test_hook_stop.py")
set_tests_properties(docs.paths PROPERTIES LABELS docs)

add_test(NAME claims.unit COMMAND python3 -B -I "${CMAKE_CURRENT_LIST_DIR}/claims-test.py")
add_test(NAME rules.unit COMMAND python3 -B -I "${CMAKE_CURRENT_LIST_DIR}/rules-test.py")

add_test(NAME edx.unit COMMAND python3 -B -m unittest discover -s tests
        WORKING_DIRECTORY "${FIRMWARE}/../edx")
