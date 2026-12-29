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

set(unchanged [=[passed=$0; inputs=("${@:1:5}"); shift 5
if [[ -e $passed && -z $(find "${inputs[@]}" -newer "$passed" -print -quit) ]]; then exit 0; fi
touch "$passed.started" && "$@" && mv "$passed.started" "$passed"]=])
add_test(NAME lisa COMMAND bash -c "${unchanged}" "${CMAKE_CURRENT_BINARY_DIR}/lisa.passed"
        "${FIRMWARE}/../x86bart/lisa" "${FIRMWARE}/../x86bart/ir" "${FIRMWARE}/../x86bart/cli"
        "${FIRMWARE}/../x86bart/tests/check-lisa.py" "${FIRMWARE}/.clang-tidy"
        "${CMAKE_CTEST_COMMAND}" --build-and-test "${FIRMWARE}/../x86bart/lisa" "${CMAKE_CURRENT_BINARY_DIR}/lisa"
        --build-generator "${CMAKE_GENERATOR}" --build-noclean --build-options -DLISA_TIDY=ON
        --test-command "${CMAKE_CTEST_COMMAND}" -j8 --output-on-failure)
set_tests_properties(lisa PROPERTIES LABELS lisa TIMEOUT 900)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/no-software")
add_test(NAME runtime COMMAND "${CMAKE_CTEST_COMMAND}" --build-and-test "${FIRMWARE}/../x86bart/emulator/arm64" "${CMAKE_CURRENT_BINARY_DIR}/runtime"
        --build-generator "${CMAKE_GENERATOR}" --build-noclean --build-target runtime-tests
        --build-options "-DEMULATOR_SOFTWARE=${CMAKE_CURRENT_BINARY_DIR}/no-software"
        --test-command "${CMAKE_CTEST_COMMAND}" --no-tests=error --output-on-failure)
set_tests_properties(runtime PROPERTIES LABELS runtime TIMEOUT 900)

add_test(NAME input-queue COMMAND "${CMAKE_CTEST_COMMAND}" --build-and-test "${CMAKE_CURRENT_LIST_DIR}/input" "${CMAKE_CURRENT_BINARY_DIR}/input"
        --build-generator "${CMAKE_GENERATOR}" --build-noclean
        --test-command "${CMAKE_CTEST_COMMAND}" --no-tests=error --output-on-failure)
set_tests_properties(input-queue PROPERTIES LABELS firmware TIMEOUT 60)

add_test(NAME framebuffer COMMAND "${CMAKE_CTEST_COMMAND}" --build-and-test "${CMAKE_CURRENT_LIST_DIR}/framebuffer" "${CMAKE_CURRENT_BINARY_DIR}/framebuffer"
        --build-generator "${CMAKE_GENERATOR}" --build-noclean
        --test-command "${CMAKE_CTEST_COMMAND}" --no-tests=error --output-on-failure)
set_tests_properties(framebuffer PROPERTIES LABELS firmware TIMEOUT 60)

add_test(NAME edx.unit COMMAND python3 -B -m unittest discover -s tests
        WORKING_DIRECTORY "${FIRMWARE}/../edx")
set_tests_properties(firmware.includes docs.paths guard.unit hook-stop.unit edx.unit PROPERTIES TIMEOUT 10)
