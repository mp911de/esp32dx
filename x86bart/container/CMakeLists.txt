cmake_minimum_required(VERSION 3.24)
project(container C)

add_library(container STATIC mz.c lzexe.c pklite.c exepack.c slr.c)
target_include_directories(container PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(container PUBLIC c_std_11)
target_compile_options(container PRIVATE -Wall -Wextra -Werror)
