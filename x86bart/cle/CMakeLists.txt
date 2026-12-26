cmake_minimum_required(VERSION 3.24)
project(cle C)

add_library(cle STATIC mz.c ne.c lzexe.c pklite.c exepack.c slr.c cle-file.c file.c)
target_include_directories(cle PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(cle PUBLIC c_std_11)
target_compile_options(cle PRIVATE -Wall -Wextra -Werror)

add_executable(clets clets.c ../cli/cli.c)
target_include_directories(clets PRIVATE ../cli)
target_link_libraries(clets PRIVATE cle)
target_compile_options(clets PRIVATE -Wall -Wextra -Werror)

add_executable(cle-fuzz ../tests/cle-fuzz.c)
target_link_libraries(cle-fuzz PRIVATE cle)
target_compile_options(cle-fuzz PRIVATE -Wall -Wextra -Werror)

enable_testing()
foreach(case reads jump entry-header entry-end origin segment short)
    add_test(NAME check-clets-kernel.${case} COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/../tests/check-clets-kernel.sh"
        $<TARGET_FILE:clets> ${case})
endforeach()
foreach(case reads data cut)
    add_test(NAME check-clets-ne.${case} COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/../tests/check-clets-ne.sh"
        $<TARGET_FILE:clets> ${case})
endforeach()
foreach(case program damaged older)
    add_test(NAME check-clets-crc.${case} COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/../tests/check-clets-crc.sh"
        $<TARGET_FILE:clets> $<TARGET_FILE:cle-fuzz> ${case})
endforeach()
