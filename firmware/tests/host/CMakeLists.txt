cmake_minimum_required(VERSION 3.22)
project(esp386dx-host NONE)
enable_testing()

get_filename_component(FIRMWARE "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

add_test(NAME firmware.includes
        COMMAND "${CMAKE_COMMAND}" "-DFIRMWARE=${FIRMWARE}" -P "${CMAKE_CURRENT_LIST_DIR}/includes.cmake")
set_tests_properties(firmware.includes PROPERTIES LABELS firmware)

file(GLOB_RECURSE scripts CONFIGURE_DEPENDS "${FIRMWARE}/*.sh" "${FIRMWARE}/../tools/*.sh" "${FIRMWARE}/../.claude/skills/*.sh")
list(FILTER scripts EXCLUDE REGEX "/firmware/(build|managed_components)/")
add_test(NAME lint.ruff
        COMMAND ruff check --no-cache --select F --extend-exclude "build,managed_components" . ../tools
        WORKING_DIRECTORY "${FIRMWARE}")
add_test(NAME lint.shellcheck COMMAND shellcheck ${scripts})
foreach(rule gates pins patches)
    add_test(NAME lint.${rule} COMMAND "${CMAKE_CURRENT_LIST_DIR}/rules.py" ${rule} "${FIRMWARE}")
endforeach()
set_tests_properties(lint.ruff lint.shellcheck lint.gates lint.pins lint.patches PROPERTIES LABELS lint)

add_test(NAME docs.paths COMMAND "${FIRMWARE}/../tools/check-docs.py")
set_tests_properties(docs.paths PROPERTIES LABELS docs)
