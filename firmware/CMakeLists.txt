cmake_minimum_required(VERSION 3.22)

if(ESP386_DEPS_ONLY)
    project(esp386dx-deps NONE)
    add_custom_target(check-deps COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_SOURCE_DIR}/cmake/check-deps.cmake" VERBATIM)
    find_program(BREW_EXECUTABLE brew)
    add_custom_target(build-deps COMMAND "${BREW_EXECUTABLE}" bundle install --file "${CMAKE_SOURCE_DIR}/Brewfile"
            USES_TERMINAL VERBATIM)
    return()
endif()

if(ESP386_NATIVE)
    project(esp386dx-native LANGUAGES C)
    include(cmake/dependencies.cmake)
    add_subdirectory(native)
    include(tests/gates.cmake)
    return()
endif()

file(GLOB_RECURSE ESP386_FORMAT_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/main/*.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/main/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/main/*.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/main/*.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/components/*.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/components/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/components/*.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/components/*.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../x86bart/ir/*.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/../x86bart/ir/*.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/../x86bart/lisa/*.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/../x86bart/lisa/*.h")

if(ESP386_FORMAT_ONLY)
    project(esp386dx-format NONE)
    find_program(CLANG_FORMAT_EXECUTABLE NAMES clang-format REQUIRED)
    add_custom_target(format COMMAND "${CLANG_FORMAT_EXECUTABLE}" "--style=file:${CMAKE_SOURCE_DIR}/.clang-format" -i -- ${ESP386_FORMAT_SOURCES}
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" COMMENT "Formatting project sources" VERBATIM)
    return()
endif()

if(NOT DEFINED ENV{IDF_PATH})
    message(FATAL_ERROR "Activate ESP-IDF first: source ~/.espressif/tools/activate_idf_v6.1.sh")
endif()

get_filename_component(ESP386_VARIANT "${CMAKE_BINARY_DIR}" NAME)
set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
set(SDKCONFIG_DEFAULTS sdkconfig.defaults)
set(radio OFF)
set(bluetooth OFF)
set(mt32 OFF)
if(NOT IDF_TARGET STREQUAL "linux")
    if(NOT ESP386_VARIANT MATCHES "^p4pc(\\+radio(-s3)?)?(\\+bart)?(\\+mt32)?(\\+trace)?(\\+test)?(\\+debug)?$")
        message(FATAL_ERROR "The build folder name \"${ESP386_VARIANT}\" is not valid. "
                "Use p4pc and add any of +radio or +radio-s3, +bart, +mt32, +trace +test +debug, each once and in this order.")
    endif()
    string(REPLACE "+" ";sdkconfig." feature_defaults "sdkconfig.board.${ESP386_VARIANT}")
    list(APPEND SDKCONFIG_DEFAULTS ${feature_defaults})
    if("sdkconfig.radio" IN_LIST SDKCONFIG_DEFAULTS)
        set(radio ON)
        set(bluetooth ON)
    elseif("sdkconfig.radio-s3" IN_LIST SDKCONFIG_DEFAULTS)
        set(radio ON)
    endif()
    if("sdkconfig.mt32" IN_LIST SDKCONFIG_DEFAULTS)
        set(mt32 ON)
        list(REMOVE_ITEM SDKCONFIG_DEFAULTS sdkconfig.mt32)
    endif()
endif()

set(version_file "${CMAKE_CURRENT_SOURCE_DIR}/version.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${version_file}")
file(STRINGS "${version_file}" ESP386_VERSION)
execute_process(COMMAND git rev-parse --short HEAD WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        OUTPUT_VARIABLE ESP386_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git status --porcelain --untracked-files=no WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        OUTPUT_VARIABLE ESP386_CHANGES ERROR_QUIET)
set(PROJECT_VER "${ESP386_VERSION}")
if(ESP386_COMMIT)
    string(APPEND PROJECT_VER "-${ESP386_COMMIT}")
endif()
if(ESP386_CHANGES)
    string(APPEND PROJECT_VER "-dirty")
endif()
set(ESP386_DEPS "${CMAKE_CURRENT_SOURCE_DIR}/build/_deps")
include(cmake/dependencies.cmake)
esp386_dependency(tiny386)
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/external")
if(NOT IDF_TARGET STREQUAL "linux")
    foreach(component esp_codec_dev esp_lcd_touch esp_lcd_touch_gt911 mdns rpi_touch_display_2)
        esp386_dependency(${component})
        file(CREATE_LINK "${${component}_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/external/${component}" SYMBOLIC)
        list(APPEND EXTRA_COMPONENT_DIRS "${CMAKE_BINARY_DIR}/external/${component}")
    endforeach()
endif()
if(radio)
    esp386_dependency(esp_hosted)
    file(CREATE_LINK "${esp_hosted_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/external/esp_hosted" SYMBOLIC)
    list(APPEND EXTRA_COMPONENT_DIRS "${CMAKE_BINARY_DIR}/external/esp_hosted")
endif()
if(mt32)
    esp386_dependency(munt)
    file(CREATE_LINK "${munt_SOURCE_DIR}/mt32emu" "${CMAKE_BINARY_DIR}/external/mt32emu" SYMBOLIC)
    list(APPEND EXTRA_COMPONENT_DIRS "${CMAKE_BINARY_DIR}/external/mt32emu")
endif()
file(REMOVE "${SDKCONFIG}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${SDKCONFIG_DEFAULTS})
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(IDF_COMPONENT_MANAGER 0)
idf_build_set_property(ESP386_RADIO "${radio}")
idf_build_set_property(ESP386_BLUETOOTH "${bluetooth}")
idf_build_set_property(ESP386_MT32 "${mt32}")
if(mt32)
    idf_build_set_property(COMPILE_DEFINITIONS BUDGET_GUEST_MEMORY_MB=15 APPEND)
    idf_build_set_property(COMPILE_DEFINITIONS ESP386_MT32=1 APPEND)
endif()
idf_build_set_property(DEPENDENCIES_LOCK dependencies.lock.${IDF_TARGET})
idf_build_set_property(MINIMAL_BUILD ON)
project(esp386dx)
include(cmake/resources.cmake)

idf_component_get_property(main_lib main COMPONENT_LIB)
target_compile_definitions(${main_lib} PRIVATE "ESP386_VARIANT=\"${ESP386_VARIANT}\"")
if(IDF_TARGET STREQUAL "linux")
    return()
endif()
idf_component_get_property(panel_lib rpi_touch_display_2 COMPONENT_LIB)
target_link_libraries(${panel_lib} PUBLIC idf::esp_lcd_touch)
set(ESP386_IMAGES "${CMAKE_SOURCE_DIR}/build/images")
add_custom_command(TARGET app POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${ESP386_IMAGES}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_BINARY_DIR}/${CMAKE_PROJECT_NAME}.bin"
                "${ESP386_IMAGES}/${CMAKE_PROJECT_NAME}-${ESP386_VARIANT}-${PROJECT_VER}.bin"
        VERBATIM)

add_custom_target(flash-device
        COMMAND "${CMAKE_SOURCE_DIR}/tools/console.sh"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        DEPENDS flash USES_TERMINAL VERBATIM)

if(NOT CMAKE_C_COMPILER_ID STREQUAL "GNU")
    message(FATAL_ERROR "The firmware builds with the GCC toolchain. Configure with a preset of CMakePresets.json.")
endif()
find_program(CLANG_TIDY_EXECUTABLE NAMES clang-tidy)
if(NOT CLANG_TIDY_EXECUTABLE)
    message(FATAL_ERROR "No clang-tidy on the ESP-IDF path. Install the esp-clang of the ESP-IDF tools.")
endif()
get_filename_component(clang_directory "${CLANG_TIDY_EXECUTABLE}" DIRECTORY)
find_program(CLANG_FORMAT_EXECUTABLE NAMES clang-format HINTS "${clang_directory}" NO_DEFAULT_PATH REQUIRED)
find_program(CLANG_EXECUTABLE NAMES clang HINTS "${clang_directory}" NO_DEFAULT_PATH REQUIRED)
set(format_checked "${CMAKE_BINARY_DIR}/format-checked")
add_custom_command(OUTPUT "${format_checked}"
        COMMAND "${CLANG_FORMAT_EXECUTABLE}" "--style=file:${CMAKE_SOURCE_DIR}/.clang-format" --dry-run --Werror ${ESP386_FORMAT_SOURCES}
        COMMAND "${CMAKE_COMMAND}" -E touch "${format_checked}"
        DEPENDS ${ESP386_FORMAT_SOURCES} "${CMAKE_SOURCE_DIR}/.clang-format"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        COMMENT "Checking C/C++ formatting"
        VERBATIM)
add_custom_target(format-check DEPENDS "${format_checked}")

function(wait_for_format_check directory)
    get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target ${targets})
        get_target_property(type ${target} TYPE)
        if(type MATCHES "^(STATIC_LIBRARY|OBJECT_LIBRARY|EXECUTABLE)$" OR target STREQUAL "bootloader")
            add_dependencies(${target} format-check)
        endif()
    endforeach()
    get_property(subdirectories DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(subdirectory ${subdirectories})
        wait_for_format_check("${subdirectory}")
    endforeach()
endfunction()
wait_for_format_check("${CMAKE_SOURCE_DIR}")

execute_process(COMMAND "${CLANG_EXECUTABLE}" -print-resource-dir OUTPUT_VARIABLE resource_directory
        OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
get_filename_component(gcc_root "${CMAKE_C_COMPILER}/../.." ABSOLUTE)
set(tidy "${CMAKE_SOURCE_DIR}/cmake/clang-tidy.sh" "${CLANG_TIDY_EXECUTABLE}"
        "--extra-arg=-resource-dir=${resource_directory}"
        --extra-arg=-march=rv32i2p1_m2p0_a2p1_f2p2_c2p0_zicsr2p0_zifencei2p0_zcb1p0_zcmt1p0 --extra-arg=-mtune=generic
        --extra-arg=-nostdlibinc "--extra-arg=-isystem${gcc_root}/picolibc/include"
        "--extra-arg=-isystem${gcc_root}/riscv32-esp-elf/include" --extra-arg=-Qunused-arguments
        --extra-arg=-Wno-unknown-warning-option)
idf_build_get_property(components BUILD_COMPONENTS)
foreach(component ${components})
    idf_component_get_property(dir ${component} COMPONENT_DIR)
    idf_component_get_property(lib ${component} COMPONENT_LIB)
    get_target_property(type ${lib} TYPE)
    if(dir MATCHES "^${CMAKE_SOURCE_DIR}/(main$|components/)" AND NOT type STREQUAL "INTERFACE_LIBRARY")
        target_compile_options(${lib} PRIVATE -Wshadow)
        if(NOT component MATCHES "^(tinyusb|vgafont)$")
            target_compile_options(${lib} PRIVATE -fno-merge-constants)
        endif()
        set_target_properties(${lib} PROPERTIES C_CLANG_TIDY "${tidy}")
    endif()
endforeach()
