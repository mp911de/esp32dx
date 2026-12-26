cmake_minimum_required(VERSION 3.24)
project(frinc C)

add_subdirectory(../cle cle)
add_executable(frinc main.c unlz.c load.c)
target_link_libraries(frinc PRIVATE cle)
target_compile_features(frinc PRIVATE c_std_11)
target_compile_options(frinc PRIVATE -Wall -Wextra -Werror)

add_executable(frinc-dump dump.c ../cli/cli.c)
target_include_directories(frinc-dump PRIVATE ../cli)
target_link_libraries(frinc-dump PRIVATE cle)
target_compile_features(frinc-dump PRIVATE c_std_11)
target_compile_options(frinc-dump PRIVATE -Wall -Wextra -Werror)
