cmake_minimum_required(VERSION 3.24)
project(cle C)

add_library(cle STATIC mz.c ne.c le.c pmw1.c causeway.c lzexe.c pklite.c diet.c upx.c lzma.c apack.c wwpack.c ainexe.c ucexe.c exepack.c slr.c cle-file.c file.c)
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

foreach(test check-clets qgen-ne qgen-le)
    add_executable(${test} ../tests/${test}.c)
    target_compile_features(${test} PRIVATE c_std_11)
    target_compile_options(${test} PRIVATE -Wall -Wextra -Werror)
endforeach()

enable_testing()
foreach(case kernel.reads kernel.jump kernel.entry-header kernel.entry-end kernel.origin kernel.segment kernel.short
        diet.unpacks upx.unpacks upx.lzexe upx.pklite apack.unpacks wwpack.unpacks ainexe.unpacks ucexe.unpacks
        ne.reads ne.data ne.cut le.reads le.bound le.offset16 le.reads-object-without-pages le.data le.cut
        pmw1.reads pmw1.rejects-wrong-size crc.program crc.damaged crc.older)
    add_test(NAME check-clets-${case} COMMAND check-clets $<TARGET_FILE:clets> $<TARGET_FILE:cle-fuzz> ${case})
endforeach()
