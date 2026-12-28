cmake_minimum_required(VERSION 3.22)

if(NOT DEFINED ENV{IDF_PATH})
    message(FATAL_ERROR "Activate ESP-IDF first: source ~/.espressif/tools/activate_idf_v6.1.sh")
endif()
set(ESP386_DEPS "${CMAKE_CURRENT_LIST_DIR}/../firmware/build/_deps")
include("${CMAKE_CURRENT_LIST_DIR}/../firmware/cmake/dependencies.cmake")
esp386_dependency(esp_hosted)
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/external")
file(CREATE_LINK "${esp_hosted_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/external/esp_hosted" SYMBOLIC)
set(EXTRA_COMPONENT_DIRS "${CMAKE_BINARY_DIR}/external/esp_hosted")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(IDF_COMPONENT_MANAGER 0)
idf_build_set_property(MINIMAL_BUILD ON)
project(radio)

idf_build_get_property(python PYTHON)
set(system_reset "")
if(IDF_TARGET STREQUAL "esp32s3")
    set(system_reset COMMAND sh -c "exec \"$0\" -m esptool $\{ESPPORT:+-p $ESPPORT} --chip esp32s3 --after watchdog-reset read-mac" "${python}")
endif()
add_custom_target(flash-device
        ${system_reset}
        COMMAND "${python}" "$ENV{IDF_PATH}/tools/idf.py" -B "${CMAKE_BINARY_DIR}" monitor
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        DEPENDS flash USES_TERMINAL VERBATIM)
