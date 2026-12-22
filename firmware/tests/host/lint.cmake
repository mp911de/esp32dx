include("${CMAKE_CURRENT_LIST_DIR}/time-limit.cmake")
file(GLOB_RECURSE scripts CONFIGURE_DEPENDS "${FIRMWARE}/*.sh" "${FIRMWARE}/../tools/*.sh" "${FIRMWARE}/../.claude/skills/*.sh"
        "${FIRMWARE}/../x86bart/*.sh")
list(FILTER scripts EXCLUDE REGEX "/firmware/(build|managed_components)/")
add_test(NAME lint.ruff
        COMMAND ruff check --no-cache --select F --extend-exclude "build,managed_components" . ../tools ../claude-win311 ../edx ../x86bart
        WORKING_DIRECTORY "${FIRMWARE}")
add_test(NAME lint.shellcheck COMMAND shellcheck -x --source-path=SCRIPTDIR ${scripts})
foreach(rule gates pins hashes patches psram)
    add_test(NAME lint.${rule} COMMAND "${CMAKE_CURRENT_LIST_DIR}/rules.py" ${rule} "${FIRMWARE}")
endforeach()
add_test(NAME lint.overlays COMMAND python3 -B "${FIRMWARE}/../x86bart/tests/check-overlays.py")
set(lint lint.ruff lint.shellcheck lint.gates lint.pins lint.hashes lint.patches lint.psram lint.overlays)
set_tests_properties(${lint} PROPERTIES LABELS lint)
time_limit(lint 5 ${lint})
