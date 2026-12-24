cmake_minimum_required(VERSION 3.25)
project(esp386dx NONE)

enable_testing()
set(FIRMWARE "${CMAKE_CURRENT_SOURCE_DIR}/firmware")
include(firmware/tests/host/lint.cmake)
add_custom_target(lint
    COMMAND "${CMAKE_CTEST_COMMAND}" -L "^lint$" --no-tests=error --output-on-failure
    USES_TERMINAL VERBATIM)

function(workflows directory)
    set(presets "${CMAKE_CURRENT_SOURCE_DIR}/${directory}/CMakePresets.json")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${presets}")
    file(READ "${presets}" json)
    string(JSON count LENGTH "${json}" workflowPresets)
    math(EXPR last "${count} - 1")
    foreach(index RANGE ${last})
        string(JSON name GET "${json}" workflowPresets ${index} name)
        add_custom_target(${name}
            COMMAND ${ARGN} "${CMAKE_COMMAND}" --workflow --preset "${name}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/${directory}"
            USES_TERMINAL VERBATIM)
        if(NOT name MATCHES "^(format|check-deps|build-deps)$")
            add_dependencies(${name} lint)
        endif()
    endforeach()
endfunction()

set(idf "${CMAKE_CURRENT_SOURCE_DIR}/firmware/tools/idf-run.sh")
workflows(firmware "${idf}")
workflows(radio "${idf}")
workflows(claude-win311)
workflows(esp386vga.drv)
