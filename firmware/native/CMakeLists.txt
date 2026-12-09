if(NOT APPLE OR NOT CMAKE_C_COMPILER_ID STREQUAL "AppleClang")
  message(FATAL_ERROR "The native Gate requires macOS and Apple clang")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

foreach(dependency tiny386 seabios test386 freedos freedos_cdrom)
  esp386_dependency(${dependency})
endforeach()
set(TINY386 "${tiny386_SOURCE_DIR}")
include(../cmake/tiny386.cmake)

set(DEVICE_SOURCES ${TINY386_DEVICE_SOURCES})
list(TRANSFORM DEVICE_SOURCES PREPEND "${TINY386}/")
set_source_files_properties("${TINY386}/pc.c" PROPERTIES COMPILE_DEFINITIONS
  "i8254_ioport_write=native_pit_write;pcspk_ioport_write=native_speaker_write")
add_library(tiny386_devices OBJECT ${DEVICE_SOURCES})
target_include_directories(tiny386_devices SYSTEM PUBLIC "${TINY386}")
target_compile_definitions(tiny386_devices PRIVATE ${TINY386_FEATURES} time=native_time clock_gettime=native_clock_gettime)
target_compile_options(tiny386_devices PRIVATE -fno-strict-aliasing)

foreach(core tiny386 tiny386_fast)
  add_library(${core} STATIC $<TARGET_OBJECTS:tiny386_devices>)
  target_include_directories(${core} SYSTEM PUBLIC "${TINY386}")
  target_compile_definitions(${core} PRIVATE ${TINY386_FEATURES} time=native_time clock_gettime=native_clock_gettime)
  target_compile_options(${core} PRIVATE -fno-strict-aliasing)
  target_link_libraries(${core} PUBLIC m)
endforeach()
target_sources(tiny386 PRIVATE "${TINY386}/${TINY386_INTERPRETER_SOURCE}")
target_sources(tiny386_fast PRIVATE "${TINY386}/${TINY386_FAST_SOURCE}")
target_compile_definitions(tiny386_fast PRIVATE USE_FAST)

add_library(native_host STATIC platform.c audio-ports.c)
target_compile_options(native_host PRIVATE -Wall -Wextra -Werror -pedantic)
target_include_directories(native_host SYSTEM PUBLIC "${TINY386}")
add_library(native_platform STATIC clock.c screen.c)
target_link_libraries(native_platform PUBLIC native_host)
target_compile_options(native_platform PRIVATE -Wall -Wextra -Werror -pedantic)
target_include_directories(native_platform SYSTEM PUBLIC "${TINY386}")

function(native_executable name source core)
  add_executable(${name} ${source})
  target_compile_options(${name} PRIVATE -Wall -Wextra -Werror -pedantic)
  target_link_libraries(${name} PRIVATE native_platform ${core})
endfunction()
native_executable(esp386dx-native "main.c;actions.c;report.c;audio.c" tiny386_fast)
native_executable(check-screen check-screen.c tiny386_fast)
native_executable(test386-native cpu.c tiny386)
native_executable(test386-native-fast cpu.c tiny386_fast)

include(../cmake/seabios.cmake)
esp386_seabios("${TINY386}" bios_dir)
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/bios.bin" "${CMAKE_BINARY_DIR}/vgabios.bin"
  COMMAND "${CMAKE_COMMAND}" -E copy "${bios_dir}/bios.bin" "${bios_dir}/vgabios.bin" "${CMAKE_BINARY_DIR}"
  DEPENDS "${bios_dir}/bios.bin" "${bios_dir}/vgabios.bin" VERBATIM)
configure_file("${freedos_SOURCE_DIR}/144m/x86BOOT.img" "${CMAKE_BINARY_DIR}/freedos.img" COPYONLY)
configure_file("${freedos_cdrom_SOURCE_DIR}/FD14LITE.img" "${CMAKE_BINARY_DIR}/freedos-cdrom.img" COPYONLY)

find_program(HDIUTIL_EXECUTABLE hdiutil REQUIRED)
find_program(TOUCH_EXECUTABLE touch REQUIRED)
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/cdrom/first" "${CMAKE_BINARY_DIR}/cdrom/second")
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/cdrom/first/ALPHA.TXT" CONTENT "First Exchange disc\n")
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/cdrom/second/BRAVO.TXT" CONTENT "Second Exchange disc\n")
foreach(disc first second)
  if(disc STREQUAL "first")
    set(marker ALPHA)
  else()
    set(marker BRAVO)
  endif()
  add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/cdrom/${disc}.iso"
    COMMAND "${TOUCH_EXECUTABLE}" -t 200001010000 "${CMAKE_BINARY_DIR}/cdrom/${disc}/${marker}.TXT"
    COMMAND "${HDIUTIL_EXECUTABLE}" makehybrid -iso -joliet -default-volume-name EXCHANGE
      -o "${CMAKE_BINARY_DIR}/cdrom/${disc}.iso" "${CMAKE_BINARY_DIR}/cdrom/${disc}"
    DEPENDS "${CMAKE_BINARY_DIR}/cdrom/${disc}/${marker}.TXT" VERBATIM)
endforeach()
add_custom_target(cdrom-media ALL DEPENDS "${CMAKE_BINARY_DIR}/cdrom/first.iso" "${CMAKE_BINARY_DIR}/cdrom/second.iso")

find_program(NASM_EXECUTABLE nasm REQUIRED)
file(REAL_PATH "${NASM_EXECUTABLE}" nasm)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
file(GLOB_RECURSE test386_inputs LIST_DIRECTORIES false "${test386_SOURCE_DIR}/*")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/cpu/roms.stamp"
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/prepare-cpu.py" "${test386_SOURCE_DIR}"
          "${CMAKE_BINARY_DIR}/cpu" "${nasm}"
  COMMAND "${CMAKE_COMMAND}" -E touch "${CMAKE_BINARY_DIR}/cpu/roms.stamp"
  DEPENDS prepare-cpu.py cpu-expectations.json "${nasm}" ${test386_inputs} VERBATIM)
add_custom_target(native-media ALL DEPENDS "${CMAKE_BINARY_DIR}/bios.bin" "${CMAKE_BINARY_DIR}/vgabios.bin"
  "${CMAKE_BINARY_DIR}/cpu/roms.stamp")

file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/dos/install.cmake" CONTENT [=[
include("@CMAKE_CURRENT_SOURCE_DIR@/../cmake/dependencies.cmake")
set(dos "@CMAKE_BINARY_DIR@/dos")
file(MAKE_DIRECTORY "${dos}")
file(LOCK "${dos}/msdos622.lock" GUARD PROCESS TIMEOUT 900)
set(emulator "@CMAKE_BINARY_DIR@/esp386dx-native")
set(bios "@CMAKE_BINARY_DIR@/bios.bin")
set(vgabios "@CMAKE_BINARY_DIR@/vgabios.bin")
file(SHA256 "${CMAKE_CURRENT_LIST_FILE}" key)
foreach(input "${emulator}" "${bios}" "${vgabios}")
  file(SHA256 "${input}" digest)
  string(APPEND key "${digest}")
endforeach()
foreach(i RANGE 1 3)
  esp386_dependency(msdos_disk${i})
  file(SHA256 "${msdos_disk${i}_FILE}" digest)
  string(APPEND key "${digest}")
endforeach()
if(EXISTS "${dos}/msdos622.img" AND EXISTS "${dos}/msdos622.key")
  file(READ "${dos}/msdos622.key" previous)
  if(previous STREQUAL key)
    message(STATUS "MS-DOS image cached: ${dos}/msdos622.img")
    return()
  endif()
endif()
file(REMOVE "${dos}/msdos622.key")
foreach(i RANGE 1 3)
  configure_file("${msdos_disk${i}_FILE}" "${dos}/disk${i}.img" COPYONLY)
endforeach()
execute_process(COMMAND "@Python3_EXECUTABLE@" -c
  "import sys; f=open(sys.argv[1], 'wb'); f.truncate(64*1024*1024); f.close()"
  "${dos}/msdos622.img" COMMAND_ERROR_IS_FATAL ANY)
string(ASCII 13 enter)
execute_process(COMMAND "${emulator}" --bios "${bios}" --vga-bios "${vgabios}"
  --disk "${dos}/msdos622.img" --floppy "${dos}/disk1.img" --keyboard de
  --after EINGABETASTE --type "${enter}"
  --after "Nichtzugeordneten Speicherplatz konfigurieren" --type "${enter}"
  --after "Setup wird Ihren Computer jetzt neu starten." --type "${enter}"
  --after "Die Einstellungen sind richtig." --type "${enter}"
  --after "C:\\DOS" --type "${enter}"
  --after "Setup-Diskette 2" --change-floppy "${dos}/disk2.img"
  --after "Setup-Diskette 2" --type "${enter}"
  --after "Setup-Diskette 3" --change-floppy "${dos}/disk3.img"
  --after "Setup-Diskette 3" --type "${enter}"
  --after "Entfernen Sie alle Disketten" --change-floppy -
  --after "Entfernen Sie alle Disketten" --type "${enter}"
  --expect "MS-DOS 6.22 ist nun auf Ihrem Computer installiert."
  --timeout 600 --screenshot "${dos}/setup.ppm"
  OUTPUT_FILE "${dos}/setup.log" ERROR_FILE "${dos}/setup.log" RESULT_VARIABLE result)
file(READ "${dos}/setup.log" output)
string(FIND "${output}" "Guest text screen:" start)
if(NOT start LESS 0)
  string(SUBSTRING "${output}" ${start} -1 output)
endif()
message("${output}")
if(NOT result STREQUAL "0")
  message(FATAL_ERROR "MS-DOS Setup failed: ${result}. See ${dos}/setup.log")
endif()
file(WRITE "${dos}/msdos622.key" "${key}")
]=] @ONLY)
add_custom_target(dos-image
  COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_BINARY_DIR}/dos/install.cmake"
  DEPENDS esp386dx-native native-media VERBATIM)
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/floppy.cmake" CONTENT [=[
include("@CMAKE_CURRENT_SOURCE_DIR@/../cmake/dependencies.cmake")
get_filename_component(folder "${OUT}" DIRECTORY)
file(MAKE_DIRECTORY "${folder}" "${folder}/mount")
file(LOCK "${OUT}.lock" GUARD PROCESS TIMEOUT 900)
if(COMPONENT STREQUAL "alleycat")
  esp386_dependency(alleycat)
  set(input "${alleycat_FILE}")
  set(name CAT.EXE)
elseif(COMPONENT STREQUAL "floppy_probe")
  set(input "@CMAKE_BINARY_DIR@/windows/FLOPPY.COM")
  set(name FLOPPY.COM)
else()
  set(input "${folder}/UDVD2.SYS")
  set(name UDVD2.SYS)
  file(MAKE_DIRECTORY "${folder}/readonly-source")
  execute_process(COMMAND "@HDIUTIL_EXECUTABLE@" attach -nobrowse -readonly
    -mountpoint "${folder}/readonly-source" "@CMAKE_BINARY_DIR@/freedos-cdrom.img"
    COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND /bin/cp -X "${folder}/readonly-source/FREEDOS/BIN/UDVD2.SYS"
    "${input}" RESULT_VARIABLE copied)
  execute_process(COMMAND "@HDIUTIL_EXECUTABLE@" detach "${folder}/readonly-source"
    COMMAND_ERROR_IS_FATAL ANY)
  if(NOT copied EQUAL 0)
    message(FATAL_ERROR "Cannot extract UDVD2.SYS")
  endif()
endif()
file(SHA256 "${input}" key)
file(SHA256 "${CMAKE_CURRENT_LIST_FILE}" recipe)
string(APPEND key "${recipe}")
if(EXISTS "${OUT}" AND EXISTS "${OUT}.key")
  file(READ "${OUT}.key" previous)
  if(previous STREQUAL key)
    return()
  endif()
endif()
file(REMOVE "${OUT}.key")
execute_process(COMMAND "@Python3_EXECUTABLE@" -c "import sys; f=open(sys.argv[1], 'wb'); f.truncate(1474560); f.close()" "${OUT}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND /sbin/newfs_msdos -f 1440 -I 0x20000101 -v EXCHANGE "${OUT}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "@HDIUTIL_EXECUTABLE@" attach -imagekey diskimage-class=CRawDiskImage -nobrowse -mountpoint "${folder}/mount" "${OUT}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND /bin/cp -X "${input}" "${folder}/mount/${name}" RESULT_VARIABLE copied)
execute_process(COMMAND "@TOUCH_EXECUTABLE@" -t 200001010000 "${folder}/mount/${name}" RESULT_VARIABLE touched)
execute_process(COMMAND "@HDIUTIL_EXECUTABLE@" detach "${folder}/mount" COMMAND_ERROR_IS_FATAL ANY)
if(NOT copied EQUAL 0 OR NOT touched EQUAL 0)
  message(FATAL_ERROR "Cannot populate floppy ${OUT}")
endif()
file(WRITE "${OUT}.key" "${key}")
]=] @ONLY)
add_custom_target(alleycat-media
  COMMAND "${CMAKE_COMMAND}" -DCOMPONENT=alleycat "-DOUT=${CMAKE_BINARY_DIR}/alleycat/game.img" -P "${CMAKE_BINARY_DIR}/floppy.cmake"
  VERBATIM)
add_custom_target(dos-cdrom-media
  COMMAND "${CMAKE_COMMAND}" -DCOMPONENT=udvd2 "-DOUT=${CMAKE_BINARY_DIR}/dos-cdrom/driver.img" -P "${CMAKE_BINARY_DIR}/floppy.cmake"
  VERBATIM)
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/windows/FLOPPY.COM"
  COMMAND "${NASM_EXECUTABLE}" -f bin -o "${CMAKE_BINARY_DIR}/windows/FLOPPY.COM" "${CMAKE_CURRENT_SOURCE_DIR}/floppy.asm"
  DEPENDS floppy.asm VERBATIM)
add_custom_target(windows-probe-media
  COMMAND "${CMAKE_COMMAND}" -DCOMPONENT=floppy_probe "-DOUT=${CMAKE_BINARY_DIR}/windows/probe-floppy.img" -P "${CMAKE_BINARY_DIR}/floppy.cmake"
  DEPENDS "${CMAKE_BINARY_DIR}/windows/FLOPPY.COM" VERBATIM)
configure_file(windows.cmake.in "${CMAKE_BINARY_DIR}/windows/install.cmake" @ONLY)
add_custom_target(windows-image
  COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_BINARY_DIR}/windows/install.cmake"
  DEPENDS dos-image VERBATIM)
configure_file(dos-media.cmake.in "${CMAKE_BINARY_DIR}/dos-media.cmake" @ONLY)
add_custom_target(dos-media-status
  COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_BINARY_DIR}/dos-media.cmake" VERBATIM)
add_subdirectory(window)
