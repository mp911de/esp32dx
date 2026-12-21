if(NOT APPLE OR NOT CMAKE_C_COMPILER_ID STREQUAL "AppleClang")
  message(FATAL_ERROR "The native Gate requires macOS and Apple clang")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

enable_language(OBJC)
add_executable(read-text read-text.m)
target_compile_options(read-text PRIVATE -Wall -Wextra -Werror -fobjc-arc)
target_link_libraries(read-text PRIVATE "-framework Foundation" "-framework Vision" "-framework CoreGraphics")

foreach(dependency tiny386 seabios test386 freedos freedos_cdrom miniz topbench)
  esp386_dependency(${dependency})
endforeach()
set(TINY386 "${tiny386_SOURCE_DIR}")
include(../cmake/tiny386.cmake)

set(DEVICE_SOURCES ${TINY386_DEVICE_SOURCES})
list(TRANSFORM DEVICE_SOURCES PREPEND "${TINY386}/")
set_source_files_properties("${TINY386}/pc.c" PROPERTIES COMPILE_DEFINITIONS
  "i8254_ioport_write=native_pit_write;pcspk_ioport_write=native_speaker_write")
add_library(tiny386_devices OBJECT ${DEVICE_SOURCES})
target_include_directories(tiny386_devices PRIVATE ../components/machine)
target_include_directories(tiny386_devices SYSTEM PUBLIC "${TINY386}")
target_compile_definitions(tiny386_devices PRIVATE ${TINY386_FEATURES} time=native_time clock_gettime=native_clock_gettime)
target_compile_definitions(tiny386_devices PRIVATE malloc=machine_malloc calloc=machine_calloc
  realloc=machine_realloc free=machine_free strdup=machine_strdup exit=machine_core_exit
  abort=machine_core_abort __assert_func=machine_core_assert __assert_rtn=machine_core_assert_rtn)
target_compile_options(tiny386_devices PRIVATE -fno-strict-aliasing -UNDEBUG)

foreach(core tiny386 tiny386_fast)
  add_library(${core} STATIC $<TARGET_OBJECTS:tiny386_devices>)
  target_include_directories(${core} SYSTEM PUBLIC "${TINY386}")
  target_compile_definitions(${core} PRIVATE ${TINY386_FEATURES} ${TINY386_CORE_DEFINITIONS}
    time=native_time clock_gettime=native_clock_gettime malloc=machine_malloc calloc=machine_calloc
    realloc=machine_realloc free=machine_free strdup=machine_strdup exit=machine_core_exit
    __assert_func=machine_core_assert __assert_rtn=machine_core_assert_rtn)
  target_compile_options(${core} PRIVATE -fno-strict-aliasing -UNDEBUG)
  target_link_libraries(${core} PUBLIC m)
endforeach()
target_sources(tiny386 PRIVATE "${TINY386}/${TINY386_INTERPRETER_SOURCE}")
target_sources(tiny386_fast PRIVATE "${TINY386}/${TINY386_FAST_SOURCE}")
target_compile_definitions(tiny386_fast PRIVATE USE_FAST TRACE_IO_IP)
target_compile_options(tiny386_devices PRIVATE "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/sound-events.h")

set(MACHINE "${CMAKE_CURRENT_SOURCE_DIR}/../components/machine")
add_library(framebuffer STATIC ../components/framebuffer/framebuffer.c)
target_include_directories(framebuffer PUBLIC ../components/framebuffer)
target_compile_options(framebuffer PRIVATE -Wall -Wextra -Werror -pedantic)
add_library(machine STATIC "${MACHINE}/guest-timer.c" "${MACHINE}/machine.c"
  "${MACHINE}/audio.c" "${MACHINE}/cpu-clock.c" "${MACHINE}/core-guard.c" "${MACHINE}/drives.c" "${MACHINE}/ne2000-port.c" "${MACHINE}/ps2.c" "${MACHINE}/video.c" "${MACHINE}/platform.c" "${MACHINE}/vga-text.c" "${MACHINE}/cp437.c" "${MACHINE}/allocation.c")
target_include_directories(machine PUBLIC "${MACHINE}" ../components/trace)
target_include_directories(machine SYSTEM PUBLIC "${TINY386}")
target_link_libraries(machine PUBLIC framebuffer)
target_compile_definitions(machine PRIVATE MACHINE_SLICE_US=1024 TINY386_MIXER_FRAMES=1024 I386_TIMING)
target_compile_options(machine PRIVATE -Wall -Wextra -Werror -pedantic)
add_library(native_host STATIC audio-ports.c)
target_compile_options(native_host PRIVATE -Wall -Wextra -Werror -pedantic)
target_link_libraries(native_host PUBLIC machine)
add_library(native_platform STATIC clock.c)
target_link_libraries(native_platform PUBLIC native_host)
target_compile_options(native_platform PRIVATE -Wall -Wextra -Werror -pedantic)
target_include_directories(native_platform SYSTEM PUBLIC "${TINY386}")

function(native_executable name source core)
  add_executable(${name} ${source})
  target_compile_options(${name} PRIVATE -Wall -Wextra -Werror -pedantic)
  target_link_libraries(${name} PRIVATE native_platform ${core})
endfunction()
native_executable(esp386dx-native "main.c;actions.c;text-match.c;report.c;audio.c;net-native.c" tiny386_fast)
native_executable(check-screen "check-screen.c;text-match.c;../components/guest/text-stream.c" tiny386_fast)
target_include_directories(check-screen PRIVATE ../components/guest/include ../components/service/include picture-heap)
add_library(input STATIC ../components/input/keyboard.c ../components/input/mouse.c ../components/input/media.c
  ../components/input/levels.c ../components/input/descriptor.c)
target_include_directories(input PUBLIC ../components/input/include PRIVATE ../components/runtime)
target_compile_options(input PRIVATE -Wall -Wextra -Werror -pedantic)
target_link_libraries(esp386dx-native PRIVATE input)
add_executable(input-test input-test.c)
target_compile_options(input-test PRIVATE -Wall -Wextra -Werror -pedantic)
target_link_libraries(input-test PRIVATE input)
add_executable(pairing-test pairing-test.c ../components/network/bluetooth/pairing.c)
target_include_directories(pairing-test PRIVATE ../components/network/include)
target_compile_options(pairing-test PRIVATE -Wall -Wextra -Werror -pedantic)
add_library(preboot STATIC ../components/preboot/preboot.c ../components/preboot/splash.c)
target_include_directories(preboot PUBLIC ../components/preboot)
target_compile_options(preboot PRIVATE -Wall -Wextra -Werror -pedantic)
target_compile_definitions(preboot PRIVATE I386_TIMING)
add_executable(preboot-test preboot-test.c "${TINY386}/vgafont.c")
target_compile_options(preboot-test PRIVATE -Wall -Wextra -Werror -pedantic)
target_link_libraries(preboot-test PRIVATE preboot)
add_executable(lights-test lights-test.c ../components/openrazer/mood.c
  ../components/openrazer/razer-report.c ../components/openrazer/usb.c)
target_include_directories(lights-test PRIVATE ../components/openrazer ../components/framebuffer
  ../components/input/include picture-heap)
target_compile_options(lights-test PRIVATE -Wall -Wextra -Werror -pedantic)
add_executable(led-test led-test.c)
target_include_directories(led-test PRIVATE ../components/guest)
target_compile_options(led-test PRIVATE -Wall -Wextra -Werror -pedantic)
native_executable(test386-native cpu.c tiny386)
native_executable(test386-native-fast cpu.c tiny386_fast)
native_executable(cpu-test cpu-test.c tiny386)
native_executable(cpu-test-fast cpu-test.c tiny386_fast)

add_library(display STATIC ../components/display/display.c ../components/display/level-bar.c)
target_link_libraries(display PUBLIC framebuffer)
target_include_directories(display PUBLIC ../components/display ../components/runtime)
target_compile_options(display PRIVATE -Wall -Wextra -Werror -pedantic)
foreach(tool display-render display-test)
  add_executable(${tool} ${tool}.c)
  target_link_libraries(${tool} PRIVATE display)
  target_compile_options(${tool} PRIVATE -Wall -Wextra -Werror -pedantic)
endforeach()
target_include_directories(display-test PRIVATE picture-heap)
add_executable(display-test-original-shape display-test.c ../components/display/display.c ../components/display/level-bar.c)
target_compile_definitions(display-test-original-shape PRIVATE CONFIG_ESP386_DISPLAY_ORIGINAL_SHAPE=1)
target_compile_options(display-test-original-shape PRIVATE -UNDEBUG -Wall -Wextra -Werror -pedantic)
target_include_directories(display-test-original-shape PRIVATE ../components/display ../components/runtime picture-heap)
target_link_libraries(display-test-original-shape PRIVATE framebuffer)

add_library(media STATIC ../components/media/exchange-disc.c ../components/media/shortname.c)
target_include_directories(media PUBLIC ../components/media/include)
target_compile_options(media PRIVATE -Wall -Wextra -Werror -pedantic)
target_link_libraries(machine PUBLIC media)
foreach(tool exchange-iso exchange-reader-test archive-tool)
  add_executable(${tool} ${tool}.c)
  target_compile_options(${tool} PRIVATE -Wall -Wextra -Werror -pedantic)
endforeach()
target_link_libraries(exchange-iso PRIVATE media)
target_link_libraries(exchange-reader-test PRIVATE media)
add_executable(diskview-tool diskview-tool.c ../components/media/fat-volume.c ../components/media/shortname.c)
target_include_directories(diskview-tool PRIVATE ../components/media/include)
target_compile_options(diskview-tool PRIVATE -Wall -Wextra -Werror -pedantic -fsanitize=address,undefined -fno-sanitize-recover=all)
target_link_options(diskview-tool PRIVATE -fsanitize=address,undefined)

add_library(storage STATIC ../components/storage/storage.c ../components/storage/staging.c ../components/storage/archive.c "${miniz_SOURCE_DIR}/miniz.c")
target_include_directories(storage SYSTEM PRIVATE "${miniz_SOURCE_DIR}")
set_source_files_properties("${miniz_SOURCE_DIR}/miniz.c" PROPERTIES COMPILE_OPTIONS -w)
set_property(SOURCE ../components/storage/archive.c "${miniz_SOURCE_DIR}/miniz.c" APPEND PROPERTY COMPILE_OPTIONS
  -include "${CMAKE_CURRENT_SOURCE_DIR}/../components/storage/storage-io.h")
target_link_libraries(archive-tool PRIVATE storage)
target_include_directories(storage PUBLIC ../components/storage)
target_compile_options(storage PRIVATE -Wall -Wextra -Werror -pedantic)
target_link_libraries(storage PUBLIC pthread)
target_link_libraries(machine PUBLIC storage)
foreach(component tiny386_devices media)
  target_compile_options(${component} PRIVATE -include "${CMAKE_CURRENT_SOURCE_DIR}/../components/storage/storage-io.h")
endforeach()
foreach(component tiny386 tiny386_fast media)
  target_link_libraries(${component} PUBLIC storage)
endforeach()
add_executable(storage-test storage-test.c)
target_compile_options(storage-test PRIVATE -Wall -Wextra -Werror -pedantic)
target_link_libraries(storage-test PRIVATE storage)
add_executable(storage-hold-test storage-hold-test.c)
target_compile_options(storage-hold-test PRIVATE -Wall -Wextra -Werror -pedantic)
target_link_libraries(storage-hold-test PRIVATE storage)
add_executable(storage-reader-test storage-reader-test.c)
target_compile_options(storage-reader-test PRIVATE -Wall -Wextra -Werror -pedantic)
target_link_libraries(storage-reader-test PRIVATE storage)
native_executable(storage-rom-test storage-rom-test.c tiny386_fast)
native_executable(storage-construction-test storage-construction-test.c tiny386_fast)
native_executable(storage-cdrom-test storage-cdrom-test.c tiny386_fast)
native_executable(exchange-machine-test exchange-machine-test.c tiny386_fast)
foreach(port seek case device)
  add_library(storage_${port}_port OBJECT ../components/storage/storage.c)
  target_include_directories(storage_${port}_port PRIVATE ../components/storage)
  target_compile_options(storage_${port}_port PRIVATE -Wall -Wextra -Werror -pedantic)
  add_executable(storage-${port}-test storage-${port}-test.c $<TARGET_OBJECTS:storage_${port}_port>)
  target_include_directories(storage-${port}-test PRIVATE ../components/storage)
  target_compile_options(storage-${port}-test PRIVATE -Wall -Wextra -Werror -pedantic)
  target_link_libraries(storage-${port}-test PRIVATE pthread)
endforeach()
target_compile_definitions(storage_seek_port PRIVATE fseeko=storage_test_fseeko)
target_compile_options(storage_case_port PRIVATE -include "${CMAKE_CURRENT_SOURCE_DIR}/storage-case-port.h")
target_compile_definitions(storage_device_port PRIVATE STORAGE_DEVICE)
target_compile_options(storage_device_port PRIVATE -include "${CMAKE_CURRENT_SOURCE_DIR}/storage-device-port.h")
add_library(storage_error_port OBJECT ../components/storage/storage.c)
target_include_directories(storage_error_port PRIVATE ../components/storage)
target_compile_options(storage_error_port PRIVATE -Wall -Wextra -Werror -pedantic)
target_compile_definitions(storage_error_port PRIVATE fread=storage_test_fread fwrite=storage_test_fwrite
  ferror=storage_test_ferror clearerr=storage_test_clearerr)
native_executable(storage-error-test "storage-error-test.c;$<TARGET_OBJECTS:storage_error_port>" tiny386_fast)
add_executable(storage-allocation-test storage-allocation-test.c "${MACHINE}/allocation.c")
target_include_directories(storage-allocation-test PRIVATE "${MACHINE}")
target_compile_definitions(storage-allocation-test PRIVATE MACHINE_ALLOCATION_TEST)
target_compile_options(storage-allocation-test PRIVATE -Wall -Wextra -Werror -pedantic)
include(net-build.cmake)
target_link_libraries(machine PUBLIC network)
add_executable(check-dhcp dhcp-test.c)
target_link_libraries(check-dhcp PRIVATE network)
target_compile_options(check-dhcp PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
add_executable(check-tcp tcp-test.c)
target_link_libraries(check-tcp PRIVATE network)
target_compile_options(check-tcp PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)

include(../cmake/seabios.cmake)
esp386_seabios("${TINY386}" bios_dir)
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/bios.bin" "${CMAKE_BINARY_DIR}/vgabios.bin"
  COMMAND "${CMAKE_COMMAND}" -E copy "${bios_dir}/bios.bin" "${bios_dir}/vgabios.bin" "${CMAKE_BINARY_DIR}"
  DEPENDS "${bios_dir}/bios.bin" "${bios_dir}/vgabios.bin" VERBATIM)
configure_file("${freedos_SOURCE_DIR}/144m/x86BOOT.img" "${CMAKE_BINARY_DIR}/freedos.img" COPYONLY)
configure_file("${freedos_cdrom_SOURCE_DIR}/FD14LITE.img" "${CMAKE_BINARY_DIR}/freedos-cdrom.img" COPYONLY)

find_program(TOUCH_EXECUTABLE touch REQUIRED)
find_program(HDIUTIL_EXECUTABLE hdiutil REQUIRED)
function(exchange_disc disc marker label)
  set(folder "${CMAKE_BINARY_DIR}/cdrom/${disc}")
  file(GENERATE OUTPUT "${folder}/${marker}.TXT" CONTENT "${label} Exchange disc\n")
  add_custom_command(OUTPUT "${folder}.iso"
    COMMAND "${TOUCH_EXECUTABLE}" -t 200001010000 "${folder}/${marker}.TXT"
    COMMAND "${HDIUTIL_EXECUTABLE}" makehybrid -quiet -ov -iso -joliet -o "${folder}.iso" "${folder}"
    DEPENDS "${folder}/${marker}.TXT" VERBATIM)
endfunction()
exchange_disc(first ALPHA First)
exchange_disc(second BRAVO Second)
add_custom_target(cdrom-media ALL DEPENDS "${CMAKE_BINARY_DIR}/cdrom/first.iso" "${CMAKE_BINARY_DIR}/cdrom/second.iso")

find_program(NASM_EXECUTABLE nasm REQUIRED)
native_executable(display-modes display-modes.c tiny386_fast)
native_executable(vga-boot vga-boot.c tiny386_fast)
add_library(traced_pc OBJECT "${TINY386}/pc.c")
target_include_directories(traced_pc PRIVATE ../components/machine)
target_include_directories(traced_pc SYSTEM PRIVATE "${TINY386}")
target_compile_definitions(traced_pc PRIVATE $<TARGET_PROPERTY:tiny386_devices,COMPILE_DEFINITIONS> cpui386_new=machine_cpu_new)
target_compile_options(traced_pc PRIVATE $<TARGET_PROPERTY:tiny386_devices,COMPILE_OPTIONS>)
native_executable(boot-marks "boot-marks.c;${MACHINE}/machine.c;${MACHINE}/marks.c;$<TARGET_OBJECTS:traced_pc>" tiny386_fast)
target_compile_definitions(boot-marks PRIVATE TRACE_ENABLED I386_TIMING MACHINE_SLICE_US=1024 TINY386_MIXER_FRAMES=1024)
add_executable(picture-test picture-test.c)
target_link_libraries(picture-test PRIVATE framebuffer)
target_compile_options(picture-test PRIVATE -Wall -Wextra -Werror -pedantic)
native_executable(picture-machine picture-machine.c tiny386_fast)
native_executable(redraw-test redraw-test.c tiny386_fast)
target_include_directories(picture-machine PRIVATE ../components/guest)
add_executable(picture-jpeg-test picture-jpeg-test.c ../components/service/src/jpeg-capacity.c)
target_include_directories(picture-jpeg-test PRIVATE ../components/service/src)
target_compile_options(picture-jpeg-test PRIVATE -Wall -Wextra -Werror -pedantic)
add_executable(picture-psram-test picture-psram-test.c ../components/runtime/psram.c)
target_include_directories(picture-psram-test PRIVATE ../components/runtime picture-heap)
target_compile_options(picture-psram-test PRIVATE -Wall -Wextra -Werror -pedantic)
add_executable(budget-test budget-test.c)
target_compile_definitions(budget-test PRIVATE BUDGET_RADIO_PRESENT=1)
target_include_directories(budget-test PRIVATE ../main ../components/guest/include ../components/machine picture-heap ../components/runtime ../components/framebuffer
  ../components/display ../components/service/include ../components/network/include
  ../components/media/include ../components/storage ../components/preboot ../components/sound)
target_compile_options(budget-test PRIVATE -Wall -Wextra -Werror -pedantic)
native_executable(text-visible-test text-visible-test.c tiny386_fast)
add_library(slow-card SHARED slow-card.c)
set_target_properties(slow-card PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_options(slow-card PRIVATE -Wall -Wextra -Werror -pedantic)
add_library(picture-refuse SHARED picture-refuse.c)
set_target_properties(picture-refuse PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_options(picture-refuse PRIVATE -Wall -Wextra -Werror -pedantic)
add_library(card-fault SHARED card-fault.c)
set_target_properties(card-fault PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_options(card-fault PRIVATE -Wall -Wextra -Werror -pedantic)
add_library(card-realpath SHARED card-realpath.c)
set_target_properties(card-realpath PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_options(card-realpath PRIVATE -Wall -Wextra -Werror -pedantic)
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/display-modes.img"
  COMMAND "${NASM_EXECUTABLE}" -f bin -i "${CMAKE_CURRENT_SOURCE_DIR}/"
          -o "${CMAKE_BINARY_DIR}/display-modes.img" "${CMAKE_CURRENT_SOURCE_DIR}/display-modes.asm"
  DEPENDS display-modes.asm probe.inc VERBATIM)
add_custom_target(display-modes-media DEPENDS "${CMAKE_BINARY_DIR}/display-modes.img")
file(REAL_PATH "${NASM_EXECUTABLE}" nasm)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
file(GLOB_RECURSE test386_inputs LIST_DIRECTORIES false "${test386_SOURCE_DIR}/*")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/cpu/test386-continuation.bin"
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/prepare-cpu.py" "${test386_SOURCE_DIR}"
          "${CMAKE_BINARY_DIR}/cpu" "${nasm}"
  DEPENDS prepare-cpu.py "${nasm}" ${test386_inputs} VERBATIM)
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/machine")
set(probes "")
foreach(probe fpu speed shutdown timing reset)
  add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/machine/probe-${probe}.img"
    COMMAND "${NASM_EXECUTABLE}" -f bin -i "${CMAKE_CURRENT_SOURCE_DIR}/"
            -o "${CMAKE_BINARY_DIR}/machine/probe-${probe}.img" "${CMAKE_CURRENT_SOURCE_DIR}/probe-${probe}.asm"
    DEPENDS probe-${probe}.asm probe.inc VERBATIM)
  list(APPEND probes "${CMAKE_BINARY_DIR}/machine/probe-${probe}.img")
endforeach()
add_custom_target(native-media ALL DEPENDS "${CMAKE_BINARY_DIR}/bios.bin" "${CMAKE_BINARY_DIR}/vgabios.bin"
  "${CMAKE_BINARY_DIR}/cpu/test386-continuation.bin" ${probes})

add_custom_target(dos-image
  COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/baseline.py"
    "${CMAKE_BINARY_DIR}" --through dos
  DEPENDS esp386dx-native native-media diskview-tool VERBATIM)
set(floppy_command "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/baseline.py"
  "${CMAKE_BINARY_DIR}" --media-component)
add_custom_target(topbench-media
  COMMAND ${floppy_command} topbench --source-folder "${topbench_SOURCE_DIR}" --output "${CMAKE_BINARY_DIR}/topbench/game.img"
  DEPENDS diskview-tool VERBATIM)
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/perf/perf.img"
  COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/perf-image.py"
    "${CMAKE_BINARY_DIR}/freedos.img" "${topbench_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/perf/perf.img"
  DEPENDS perf-image.py net-fat.py "${CMAKE_BINARY_DIR}/freedos.img"
    "${topbench_SOURCE_DIR}/TOPBENCH.EXE" "${topbench_SOURCE_DIR}/DATABASE.INI" VERBATIM)
add_custom_target(perf-media ALL DEPENDS "${CMAKE_BINARY_DIR}/perf/perf.img")
add_custom_target(alleycat-media
  COMMAND ${floppy_command} alleycat --output "${CMAKE_BINARY_DIR}/alleycat/game.img"
  DEPENDS diskview-tool VERBATIM)
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/exchange/one/BIG.TXT"
  COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/exchange-check.py" "${CMAKE_BINARY_DIR}" --folders
  DEPENDS exchange-check.py VERBATIM)
add_custom_target(exchange-reference-media
  COMMAND ${floppy_command} exchange --output "${CMAKE_BINARY_DIR}/exchange/reference.img"
  DEPENDS "${CMAKE_BINARY_DIR}/exchange/one/BIG.TXT" diskview-tool VERBATIM)
add_custom_target(dos-cdrom-media
  COMMAND ${floppy_command} udvd2 --output "${CMAKE_BINARY_DIR}/dos-cdrom/driver.img"
  DEPENDS diskview-tool VERBATIM)
foreach(game sokoban:floppy maniac:disk monkey:disk)
  string(REPLACE ":" ";" game "${game}")
  list(GET game 0 name)
  list(GET game 1 kind)
  add_custom_target(${name}-media
    COMMAND "${CMAKE_COMMAND}" -DGAME=${name} -DKIND=${kind} "-DOUT=${CMAKE_BINARY_DIR}/${name}/game.img"
      "-DBUILD=${CMAKE_BINARY_DIR}" "-DDOS=${CMAKE_BINARY_DIR}/dos/msdos622.img"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/games-media.cmake"
    DEPENDS baseline-image VERBATIM)
endforeach()
add_custom_target(xwing-media
  COMMAND "${CMAKE_COMMAND}" "-DOUT=${CMAKE_BINARY_DIR}/xwing" -P "${CMAKE_CURRENT_SOURCE_DIR}/xwing-media.cmake"
  DEPENDS native-media diskview-tool VERBATIM)
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/windows/FLOPPY.COM"
  COMMAND "${NASM_EXECUTABLE}" -f bin -o "${CMAKE_BINARY_DIR}/windows/FLOPPY.COM" "${CMAKE_CURRENT_SOURCE_DIR}/floppy.asm"
  DEPENDS floppy.asm VERBATIM)
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/diskview/WALK.COM"
  COMMAND "${NASM_EXECUTABLE}" -f bin -o "${CMAKE_BINARY_DIR}/diskview/WALK.COM" "${CMAKE_CURRENT_SOURCE_DIR}/diskview-walk.asm"
  DEPENDS diskview-walk.asm VERBATIM)
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/mark/MARK.COM"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/mark"
  COMMAND "${NASM_EXECUTABLE}" -f bin -o "${CMAKE_BINARY_DIR}/mark/MARK.COM" "${CMAKE_CURRENT_SOURCE_DIR}/mark.asm"
  DEPENDS mark.asm VERBATIM)
add_custom_target(mark-media DEPENDS "${CMAKE_BINARY_DIR}/mark/MARK.COM")
add_custom_target(diskview-media DEPENDS "${CMAKE_BINARY_DIR}/diskview/WALK.COM")
add_custom_target(windows-probe-media
  COMMAND ${floppy_command} floppy_probe --output "${CMAKE_BINARY_DIR}/windows/probe-floppy.img"
  DEPENDS "${CMAKE_BINARY_DIR}/windows/FLOPPY.COM" diskview-tool VERBATIM)
add_custom_target(windows-image
  COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/baseline.py"
    "${CMAKE_BINARY_DIR}" --through windows
  DEPENDS dos-image esp386dx-native native-media diskview-tool VERBATIM)
add_custom_target(baseline-image
  COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/baseline.py"
    "${CMAKE_BINARY_DIR}" --through sound
  DEPENDS esp386dx-native native-media diskview-tool VERBATIM)
add_subdirectory(window)

include(net-media.cmake)
include(input-media.cmake)

add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/baseline/BASEPROB.COM"
  COMMAND "${NASM_EXECUTABLE}" -f bin -o "${CMAKE_BINARY_DIR}/baseline/BASEPROB.COM"
    "${CMAKE_CURRENT_SOURCE_DIR}/baseline-probe.asm"
  DEPENDS baseline-probe.asm VERBATIM)
add_custom_target(baseline-probe-media DEPENDS "${CMAKE_BINARY_DIR}/baseline/BASEPROB.COM")

add_executable(sound-stress sound-stress.c "${TINY386}/sb16.c" "${TINY386}/i8257.c"
  "${TINY386}/adlib.c" "${TINY386}/fmopl.c")
target_link_libraries(sound-stress PRIVATE native_platform tiny386_fast)
target_compile_definitions(sound-stress PRIVATE ${TINY386_FEATURES})
target_compile_options(sound-stress PRIVATE "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/sound-events.h")
target_compile_options(sound-stress PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all
  -fno-omit-frame-pointer -fno-strict-aliasing)
target_link_options(sound-stress PRIVATE -fsanitize=address,undefined)

add_library(sound-clock STATIC ../components/sound/sound.c)
target_include_directories(sound-clock PUBLIC ../components/sound)
target_compile_options(sound-clock PRIVATE -Wall -Wextra -Werror -pedantic)
native_executable(boot-timing boot-timing.c tiny386_fast)
native_executable(boot-timing-interpreter boot-timing.c tiny386)
native_executable(irq-timing irq-timing.c tiny386_fast)
add_executable(queue-test queue-test.c "${MACHINE}/guest-timer.c")
target_include_directories(queue-test PRIVATE "${MACHINE}")
target_compile_options(queue-test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
add_executable(capture-test capture-test.c ../components/sound/capture-files.c)
target_include_directories(capture-test PRIVATE ../components/sound)
target_compile_options(capture-test PRIVATE -Wall -Wextra -Werror -pedantic -fsanitize=address,undefined)
target_link_options(capture-test PRIVATE -fsanitize=address,undefined)
add_executable(lineout-compare lineout-compare.c)
target_compile_options(lineout-compare PRIVATE -Wall -Wextra -Werror -pedantic)
add_executable(sound-test sound-test.c)
target_link_libraries(sound-test PRIVATE sound-clock)
target_compile_options(sound-test PRIVATE -Wall -Wextra -Werror -pedantic)
native_executable(sound-machine "sound-machine.c;audio.c" tiny386_fast)
target_link_libraries(sound-machine PRIVATE sound-clock)
native_executable(sound-device "sound-machine.c;audio.c;${MACHINE}/machine.c;${MACHINE}/audio.c" tiny386_fast)
target_link_libraries(sound-device PRIVATE sound-clock)
target_compile_definitions(sound-device PRIVATE I386_TIMING MACHINE_SLICE_US=64 TINY386_MIXER_FRAMES=64)

add_library(tiny386_live STATIC "${TINY386}/${TINY386_FAST_SOURCE}")
target_include_directories(tiny386_live SYSTEM PUBLIC "${TINY386}")
get_target_property(live_definitions tiny386_fast COMPILE_DEFINITIONS)
list(REMOVE_ITEM live_definitions I386_TIMING)
target_compile_definitions(tiny386_live PRIVATE ${live_definitions} usleep=native_live_usleep)
target_compile_options(tiny386_live PRIVATE -fno-strict-aliasing -UNDEBUG)
get_target_property(live_sources machine SOURCES)
add_executable(sound-live sound-live.c audio.c audio-ports.c ${live_sources} $<TARGET_OBJECTS:tiny386_devices>)
target_include_directories(sound-live PRIVATE "${MACHINE}" ../components/trace)
target_compile_definitions(sound-live PRIVATE MACHINE_SLICE_US=512 TINY386_MIXER_FRAMES=64)
target_compile_options(sound-live PRIVATE -Wall -Wextra -Werror -pedantic)
target_link_libraries(sound-live PRIVATE tiny386_live framebuffer media storage network m)
foreach(kind speaker sb adlib)
  string(TOUPPER "SIGNAL_${kind}" signal)
  foreach(load halted busy)
    string(TOUPPER "${load}" state)
    add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/signal-${kind}-${load}.img"
      COMMAND "${NASM_EXECUTABLE}" -f bin -i "${CMAKE_CURRENT_SOURCE_DIR}/" -D${signal} -D${state}
              -o "${CMAKE_BINARY_DIR}/signal-${kind}-${load}.img" "${CMAKE_CURRENT_SOURCE_DIR}/sound-signal.asm"
      DEPENDS sound-signal.asm probe.inc VERBATIM)
    list(APPEND signal_media "${CMAKE_BINARY_DIR}/signal-${kind}-${load}.img")
  endforeach()
endforeach()
foreach(kind sb sb8000 sb22000 sbpro8000 adlib)
  if(kind MATCHES "^sb")
    set(sound_define -DSOUND_SB=1)
    if(kind STREQUAL "sb8000")
      list(APPEND sound_define -DSOUND_FREQUENCY=8000)
    elseif(kind STREQUAL "sb22000")
      list(APPEND sound_define -DSOUND_FREQUENCY=22000)
    elseif(kind STREQUAL "sbpro8000")
      list(APPEND sound_define -DSOUND_PRO=1 -DSOUND_FREQUENCY=8000)
    endif()
  else()
    set(sound_define -DSOUND_ADLIB=1)
  endif()
  add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/sound-${kind}.img"
    COMMAND "${NASM_EXECUTABLE}" -f bin -i "${CMAKE_CURRENT_SOURCE_DIR}/" ${sound_define}
            -o "${CMAKE_BINARY_DIR}/sound-${kind}.img" "${CMAKE_CURRENT_SOURCE_DIR}/sound-probe.asm"
    DEPENDS sound-probe.asm probe.inc VERBATIM)
endforeach()
foreach(kind stereo stereo-clear)
  add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/sound-${kind}.img"
    COMMAND "${NASM_EXECUTABLE}" -f bin -i "${CMAKE_CURRENT_SOURCE_DIR}/" "$<$<STREQUAL:${kind},stereo-clear>:-DSTEREO=0>"
            -o "${CMAKE_BINARY_DIR}/sound-${kind}.img" "${CMAKE_CURRENT_SOURCE_DIR}/sound-stereo.asm"
    DEPENDS sound-stereo.asm probe.inc COMMAND_EXPAND_LISTS VERBATIM)
endforeach()
foreach(card sb16 sbpro adlib none)
  add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/sound-card-${card}.img"
    COMMAND python3 -I "${CMAKE_CURRENT_SOURCE_DIR}/sound-card.py" ${card} sound-card-${card}.bin
    COMMAND "${NASM_EXECUTABLE}" -f bin "-DCARD='sound-card-${card}.bin'" -i "${CMAKE_CURRENT_SOURCE_DIR}/"
            -o sound-card-${card}.img "${CMAKE_CURRENT_SOURCE_DIR}/sound-commands.asm"
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
    DEPENDS sound-card.py sound-commands.asm probe.inc VERBATIM)
  list(APPEND card_media "${CMAKE_BINARY_DIR}/sound-card-${card}.img")
endforeach()
foreach(kind e2 commands fast volume)
  add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/sound-${kind}.img"
    COMMAND "${NASM_EXECUTABLE}" -f bin -i "${CMAKE_CURRENT_SOURCE_DIR}/"
            -o "${CMAKE_BINARY_DIR}/sound-${kind}.img" "${CMAKE_CURRENT_SOURCE_DIR}/sound-${kind}.asm"
    DEPENDS sound-${kind}.asm probe.inc VERBATIM)
endforeach()
foreach(mode REAL VIRTUAL_8086)
  add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/sound-detect-${mode}.img"
    COMMAND "${NASM_EXECUTABLE}" -f bin -D${mode}
            -o "${CMAKE_BINARY_DIR}/sound-detect-${mode}.img" "${CMAKE_CURRENT_SOURCE_DIR}/sound-detect.asm"
    DEPENDS sound-detect.asm VERBATIM)
  list(APPEND signal_media "${CMAKE_BINARY_DIR}/sound-detect-${mode}.img")
endforeach()
foreach(bits 8 16)
  add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/stream-${bits}.img"
    COMMAND "${NASM_EXECUTABLE}" -f bin -i "${CMAKE_CURRENT_SOURCE_DIR}/" -DBITS_DMA=${bits}
            -o "${CMAKE_BINARY_DIR}/stream-${bits}.img" "${CMAKE_CURRENT_SOURCE_DIR}/sound-stream.asm"
    DEPENDS sound-stream.asm probe.inc VERBATIM)
endforeach()
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/sync-signal.img"
  COMMAND "${NASM_EXECUTABLE}" -f bin -i "${CMAKE_CURRENT_SOURCE_DIR}/"
          -o "${CMAKE_BINARY_DIR}/sync-signal.img" "${CMAKE_CURRENT_SOURCE_DIR}/sync-signal.asm"
  DEPENDS sync-signal.asm probe.inc VERBATIM)
add_custom_target(sound-media DEPENDS "${CMAKE_BINARY_DIR}/sync-signal.img" "${CMAKE_BINARY_DIR}/stream-8.img" "${CMAKE_BINARY_DIR}/stream-16.img"
  "${CMAKE_BINARY_DIR}/sound-sb.img" "${CMAKE_BINARY_DIR}/sound-adlib.img"
  "${CMAKE_BINARY_DIR}/sound-sb8000.img" "${CMAKE_BINARY_DIR}/sound-sb22000.img" "${CMAKE_BINARY_DIR}/sound-sbpro8000.img"
  "${CMAKE_BINARY_DIR}/sound-stereo.img" "${CMAKE_BINARY_DIR}/sound-stereo-clear.img"
  "${CMAKE_BINARY_DIR}/sound-e2.img" "${CMAKE_BINARY_DIR}/sound-fast.img" "${CMAKE_BINARY_DIR}/sound-volume.img"
  "${CMAKE_BINARY_DIR}/sound-commands.img" ${card_media} ${signal_media})

include(winnet-build.cmake)

include(claude-build.cmake)

add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/baseline/BASEAUD.EXE"
  COMMAND "${CMAKE_COMMAND}" "-DOUT=${CMAKE_BINARY_DIR}/baseline"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/baseline-audio.cmake"
  DEPENDS baseline-audio.c baseline-audio.cmake "${ESP386_DEPENDENCIES}" VERBATIM)
add_custom_target(baseline-audio-media DEPENDS "${CMAKE_BINARY_DIR}/baseline/BASEAUD.EXE")

add_custom_target(gate-inputs DEPENDS dos-image windows-image baseline-image windows-probe-media baseline-probe-media
  baseline-audio-media alleycat-media sokoban-media maniac-media monkey-media exchange-reference-media dos-cdrom-media
  display-modes-media sound-media net-media input-mouse-media winnet-image claude-media diskview-media)
add_dependencies(baseline-image windows-image)
