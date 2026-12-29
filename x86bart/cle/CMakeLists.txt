cmake_minimum_required(VERSION 3.24)
project(cle C)

add_library(cle STATIC mz.c ne.c le.c pmw1.c causeway.c lzexe.c pklite.c diet.c upx.c lzma.c apack.c wwpack.c ainexe.c ucexe.c exepack.c slr.c propack.c flat.c dynamix.c cle-file.c file.c)
target_include_directories(cle PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(cle PUBLIC c_std_11)
target_compile_options(cle PRIVATE -Wall -Wextra -Werror)

add_executable(clets clets.c ../cli/cli.c)
target_include_directories(clets PRIVATE ../cli)
target_link_libraries(clets PRIVATE cle)
target_compile_options(clets PRIVATE -Wall -Wextra -Werror)

foreach(test check-clets qgen-ne qgen-le qgen-flat qgen-dos)
    add_executable(${test} ../tests/${test}.c)
    target_compile_features(${test} PRIVATE c_std_11)
    target_compile_options(${test} PRIVATE -Wall -Wextra -Werror)
endforeach()

enable_testing()
foreach(case kernel.reads boot.reads boot.cut
        diet.unpacks upx.unpacks upx.lzexe upx.pklite apack.unpacks wwpack.unpacks ainexe.unpacks ucexe.unpacks
        ne.reads ne.rejects-data-segment
        le.reads le.bound le.offset16 le.reads-object-without-pages le.rejects-data-object le.start
        pmw1.reads pmw1.rejects-wrong-size
        causeway.reads causeway.unpacks crc.program)
    add_test(NAME check-clets-${case} COMMAND check-clets $<TARGET_FILE:clets> ${case})
endforeach()
