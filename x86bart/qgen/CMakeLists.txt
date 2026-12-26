cmake_minimum_required(VERSION 3.24)
project(qgen C)

set(VENV "$ENV{VENV}" CACHE PATH "Python virtual environment with meson")
if(NOT EXISTS "${VENV}/bin/meson")
    message(FATAL_ERROR "Set -DVENV to a Python virtual environment with meson and setuptools")
endif()
find_program(NINJA ninja REQUIRED)

include("${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/cmake/dependencies.cmake")
esp386_dependency(qemu)

set(build "${qemu_SOURCE_DIR}/build")
add_custom_command(OUTPUT qemu.built
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${build}"
    COMMAND "${CMAKE_COMMAND}" -E env "QEMU=${qemu_SOURCE_DIR}" "VENV=${VENV}" "${CMAKE_CURRENT_SOURCE_DIR}/conf.sh"
    COMMAND "${NINJA}" -C "${build}" qemu-system-i386
    COMMAND "${CMAKE_COMMAND}" -E touch qemu.built
    DEPENDS "${ESP386_DEPS}/qemu.stamp" conf.sh
    USES_TERMINAL VERBATIM)
add_custom_command(OUTPUT "${build}/qgen"
    COMMAND "${CMAKE_COMMAND}" -E env "QEMU=${qemu_SOURCE_DIR}" "IR_LIB=$<TARGET_FILE:ir>"
            "${CMAKE_CURRENT_SOURCE_DIR}/build.sh"
    DEPENDS qemu.built build.sh src/adapter.c src/glue.c src/emit.c src/table.c src/value.c src/value.h src/vector.c src/qgen.h ir ../ir/ir.h
            ../cle/cle-file.c ../cle/file.c ../cle/cle.h ../cle/file.h ../cle/publish.h
            ../cli/cli.c ../cli/cli.h
    VERBATIM)
add_custom_target(qgen-program DEPENDS "${build}/qgen")
add_custom_target(emitter ALL)
add_dependencies(emitter qgen-program)

add_subdirectory(../ir ir)
add_subdirectory(../frinc frinc)
add_executable(qgen-emit src/emit-main.c src/emit.c)
set_property(TARGET qgen-emit APPEND PROPERTY LINK_DEPENDS "${CMAKE_BINARY_DIR}/qemu.built")
target_link_libraries(qgen-emit PRIVATE ir)
add_dependencies(emitter qgen-emit)
set_target_properties(qgen-emit PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${build}")
