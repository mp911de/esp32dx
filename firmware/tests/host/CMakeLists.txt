cmake_minimum_required(VERSION 3.22)
project(esp386dx-host NONE)
enable_testing()

get_filename_component(FIRMWARE "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

add_test(NAME firmware.includes
        COMMAND "${CMAKE_COMMAND}" "-DFIRMWARE=${FIRMWARE}" -P "${CMAKE_CURRENT_LIST_DIR}/includes.cmake")
set_tests_properties(firmware.includes PROPERTIES LABELS firmware)

include(lint.cmake)

add_test(NAME docs.paths COMMAND "${FIRMWARE}/../tools/check-docs.py")
add_test(NAME guard.unit COMMAND python3 -B "${FIRMWARE}/../tools/test_guard.py")
add_test(NAME hook-stop.unit COMMAND python3 -B "${FIRMWARE}/../tools/test_hook_stop.py")
set_tests_properties(docs.paths PROPERTIES LABELS docs)

add_test(NAME rules.unit COMMAND python3 -B -I "${CMAKE_CURRENT_LIST_DIR}/rules-test.py")

add_test(NAME edx.unit COMMAND python3 -B -m unittest discover -s tests
        WORKING_DIRECTORY "${FIRMWARE}/../edx")

get_property(tests DIRECTORY PROPERTY TESTS)
list(FILTER tests EXCLUDE REGEX "^lint\\.(clock|time)$")
time_limit(host 10 ${tests})
