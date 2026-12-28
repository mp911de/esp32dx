file(GLOB_RECURSE scripts CONFIGURE_DEPENDS "${FIRMWARE}/cmake/*.sh" "${FIRMWARE}/components/*.sh" "${FIRMWARE}/main/*.sh"
        "${FIRMWARE}/patches/*.sh" "${FIRMWARE}/tests/*.sh" "${FIRMWARE}/tools/*.sh" "${FIRMWARE}/../tools/*.sh"
        "${FIRMWARE}/../.claude/skills/*.sh" "${FIRMWARE}/../x86bart/*.sh")
file(GLOB top CONFIGURE_DEPENDS "${FIRMWARE}/*.sh")
list(APPEND scripts ${top})
add_test(NAME lint.ruff
        COMMAND ruff check --no-cache --select F --extend-exclude "build,managed_components" . ../tools ../claude-win311 ../esp386vga.drv ../edx ../x86bart
        WORKING_DIRECTORY "${FIRMWARE}")
add_test(NAME lint.shellcheck COMMAND shellcheck -x --source-path=SCRIPTDIR ${scripts})
set_tests_properties(lint.ruff lint.shellcheck PROPERTIES LABELS lint TIMEOUT 5)
