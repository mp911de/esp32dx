file(GLOB_RECURSE scripts CONFIGURE_DEPENDS "${FIRMWARE}/cmake/*.sh" "${FIRMWARE}/components/*.sh" "${FIRMWARE}/main/*.sh"
        "${FIRMWARE}/patches/*.sh" "${FIRMWARE}/tests/*.sh" "${FIRMWARE}/tools/*.sh" "${FIRMWARE}/../tools/*.sh"
        "${FIRMWARE}/../.claude/skills/*.sh" "${FIRMWARE}/../x86bart/*.sh")
file(GLOB top CONFIGURE_DEPENDS "${FIRMWARE}/*.sh")
list(APPEND scripts ${top})
add_test(NAME lint.ruff
        COMMAND ruff check --no-cache --select F --extend-exclude "build,managed_components" . ../tools ../claude-win311 ../esp386vga.drv ../edx ../x86bart
        WORKING_DIRECTORY "${FIRMWARE}")
add_test(NAME lint.shellcheck COMMAND shellcheck -x --source-path=SCRIPTDIR ${scripts})
foreach(rule gates pins hashes patches psram fatfs)
    add_test(NAME lint.${rule} COMMAND "${CMAKE_CURRENT_LIST_DIR}/rules.py" ${rule} "${FIRMWARE}")
endforeach()
set_tests_properties(lint.ruff lint.shellcheck lint.gates lint.pins lint.hashes lint.patches lint.psram lint.fatfs
        PROPERTIES LABELS lint TIMEOUT 5)
