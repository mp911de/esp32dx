cmake_minimum_required(VERSION 3.24)
project(frinc C)

add_subdirectory(../container container)
add_executable(frinc main.c unlz.c load.c file.c)
target_link_libraries(frinc PRIVATE container)
target_compile_features(frinc PRIVATE c_std_11)
target_compile_options(frinc PRIVATE -Wall -Wextra -Werror)
