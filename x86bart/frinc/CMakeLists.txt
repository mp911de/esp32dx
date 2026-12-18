cmake_minimum_required(VERSION 3.24)
project(frinc C)

add_executable(frinc main.c unlz.c)
target_compile_features(frinc PRIVATE c_std_11)
target_compile_options(frinc PRIVATE -Wall -Wextra -Werror)
