file(GLOB_RECURSE sources
        "${FIRMWARE}/main/*.c" "${FIRMWARE}/main/*.cpp" "${FIRMWARE}/main/*.h" "${FIRMWARE}/main/*.hpp"
        "${FIRMWARE}/components/*.c" "${FIRMWARE}/components/*.cpp" "${FIRMWARE}/components/*.h"
        "${FIRMWARE}/components/*.hpp")
set(found "")
foreach (source ${sources})
    file(STRINGS "${source}" lines REGEX "#include \"\\.\\./")
    if (lines)
        string(APPEND found "\n${source}: ${lines}")
    endif ()
endforeach ()
if (found)
    message(FATAL_ERROR "Includes of \"../\":${found}")
endif ()
