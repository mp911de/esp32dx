cmake_minimum_required(VERSION 3.22)
project(tiny386-bart C)

get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(BART "${ROOT}/x86bart")
set(HERE "${CMAKE_CURRENT_LIST_DIR}")
set(COMPONENTS "${ROOT}/firmware/components")
set(EMULATOR_SOFTWARE "${ROOT}/software" CACHE PATH "Folder with one folder per app")
if(NOT IS_DIRECTORY "${EMULATOR_SOFTWARE}")
    message(FATAL_ERROR "Set EMULATOR_SOFTWARE to an existing folder")
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)

include("${ROOT}/firmware/cmake/dependencies.cmake")
include("${ROOT}/firmware/cmake/tiny386.cmake")
esp386_dependency(tiny386)

set(patch "${HERE}/tiny386-calls-translations.patch")
set(tree "${CMAKE_BINARY_DIR}/tiny386")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${patch}")
file(READ "${CMAKE_BINARY_DIR}/_deps/tiny386.stamp" key)
file(SHA256 "${patch}" digest)
string(APPEND key "\n${digest}")
set(applied "")
if(EXISTS "${tree}.stamp" AND IS_DIRECTORY "${tree}")
    file(READ "${tree}.stamp" applied)
endif()
if(NOT applied STREQUAL key)
    file(REMOVE_RECURSE "${tree}.stamp" "${tree}")
    file(COPY "${tiny386_SOURCE_DIR}/" DESTINATION "${tree}")
    esp386_apply_patch("${tree}" "${patch}" tiny386-calls-translations)
    file(GLOB_RECURSE files "${tree}/*")
    file(TOUCH_NOCREATE ${files})
    file(WRITE "${tree}.stamp" "${key}")
endif()

set(config "${CMAKE_BINARY_DIR}/config")
file(CONFIGURE OUTPUT "${config}/sdkconfig.h" CONTENT "#define CONFIG_ESP386_SOUND_SBPRO 1\n")

list(TRANSFORM TINY386_DEVICE_SOURCES PREPEND "${tree}/" OUTPUT_VARIABLE core_files)
list(APPEND core_files "${tree}/${TINY386_FAST_SOURCE}")
set(core_features ${TINY386_FEATURES})
list(REMOVE_ITEM core_features I386_TIMING)
set(host_definitions USE_FAST TINY386_MIXER_FRAMES=1024 MACHINE_SLICE_US=2048)
set(machine_files machine audio cpu-clock core-guard faults pointer ps2 sound-card video guest-timer allocation vga-text cp437
        windows-bitmap windows-color windows-cursor windows-display windows-draw windows-far windows-object windows-shape
        windows-surface windows-text)
list(TRANSFORM machine_files PREPEND "${COMPONENTS}/machine/")
list(TRANSFORM machine_files APPEND .c)
set(component_folders machine framebuffer media/include network/include runtime storage trace)
list(TRANSFORM component_folders PREPEND "${COMPONENTS}/")

add_library(emulator-core OBJECT ${core_files})
target_compile_definitions(emulator-core PRIVATE ${core_features} ${host_definitions} ${TINY386_CORE_DEFINITIONS}
        fopen=replay_open time=replay_time usleep=replay_usleep printf=core_say fprintf=core_write putchar=bios_say)
add_executable(emulator $<TARGET_OBJECTS:emulator-core> ${machine_files}
        "${COMPONENTS}/framebuffer/framebuffer.c" "${BART}/emulator/main.c")
target_compile_definitions(emulator PRIVATE ${TINY386_FEATURES} ${host_definitions})
target_compile_options(emulator-core PRIVATE -std=gnu17)
target_compile_options(emulator PRIVATE -std=gnu23)
foreach(part emulator-core emulator)
    target_compile_options(${part} PRIVATE -O2 -w -fno-strict-aliasing)
    target_include_directories(${part} PRIVATE "${tree}" "${config}" ${component_folders})
endforeach()
target_link_libraries(emulator PRIVATE m)
set_target_properties(emulator PROPERTIES OUTPUT_NAME "tiny386-bart-${CMAKE_SYSTEM_PROCESSOR}")

set(runtime "${CMAKE_BINARY_DIR}/runtime")
file(GLOB runtime_inputs CONFIGURE_DEPENDS "${BART}/runtime/*.c" "${BART}/runtime/*.h")
set(runtime_outputs "${runtime}/aot_cfg.h")
foreach(input IN LISTS runtime_inputs)
    get_filename_component(name "${input}" NAME)
    list(APPEND runtime_outputs "${runtime}/${name}")
endforeach()
add_custom_command(OUTPUT ${runtime_outputs}
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "${runtime}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${runtime}"
        COMMAND "${CMAKE_COMMAND}" -E copy ${runtime_inputs} "${runtime}"
        COMMAND "${CMAKE_COMMAND}" -E touch "${runtime}/aot_cfg.h"
        DEPENDS ${runtime_inputs} VERBATIM)

add_custom_target(emulator-sources DEPENDS ${runtime_outputs})
add_dependencies(emulator-core emulator-sources)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ROOT}/firmware/version.txt")
file(STRINGS "${ROOT}/firmware/version.txt" version LIMIT_COUNT 1)
target_sources(emulator-core PRIVATE "${runtime}/aot_rt.c")
target_include_directories(emulator-core PRIVATE "${runtime}" "${BART}/modules" "${BART}/frinc")
target_compile_definitions(emulator-core PRIVATE AOT_KEEP_CHECK NATIVE_PROGRAMS BART_PRIMARY_RV32 "BART_DIR=\".\""
        "BART_FIRMWARE=\"${version}\"")

include("${ROOT}/firmware/cmake/seabios.cmake")
esp386_dependency(seabios)
esp386_seabios("${tiny386_SOURCE_DIR}" bios)
foreach(rom bios.bin vgabios.bin)
    add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/${rom}" DEPENDS "${bios}/${rom}"
            COMMAND "${CMAKE_COMMAND}" -E copy "${bios}/${rom}" "${CMAKE_BINARY_DIR}/${rom}" VERBATIM)
endforeach()
add_custom_target(emulator-bios ALL DEPENDS "${CMAKE_BINARY_DIR}/bios.bin" "${CMAKE_BINARY_DIR}/vgabios.bin")
file(CREATE_LINK "${EMULATOR_SOFTWARE}" "${CMAKE_BINARY_DIR}/software" SYMBOLIC)

enable_testing()
file(GLOB apps CONFIGURE_DEPENDS "${EMULATOR_SOFTWARE}/*/emulator.txt")
foreach(app IN LISTS apps)
    get_filename_component(name "${app}" DIRECTORY)
    get_filename_component(name "${name}" NAME)
    file(STRINGS "${app}" runs REGEX "^(run|check) ")
    if(runs)
        add_test(NAME ${name} COMMAND "${Python3_EXECUTABLE}" -B "${HERE}/check.py" ${name} --build "${CMAKE_BINARY_DIR}")
        set_tests_properties(${name} PROPERTIES RUN_SERIAL TRUE TIMEOUT 1800)
    endif()
endforeach()
