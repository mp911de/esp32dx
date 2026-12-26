cmake_minimum_required(VERSION 3.24)
project(ir C)

add_library(ir STATIC ir.c)
target_include_directories(ir PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(ir PUBLIC c_std_11)
target_compile_options(ir PRIVATE -Wall -Wextra -Werror)
