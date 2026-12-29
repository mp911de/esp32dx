cmake_minimum_required(VERSION 3.22)
project(input-queue C)

get_filename_component(INPUT "${CMAKE_CURRENT_LIST_DIR}/../../../components/input" ABSOLUTE)
add_executable(input-queue-test input-queue-test.c "${INPUT}/input-message.c" "${INPUT}/input-queue.c")
target_include_directories(input-queue-test PRIVATE "${INPUT}/include")
target_compile_options(input-queue-test PRIVATE -std=gnu17 -g -Wall -Wextra -Werror -fsanitize=address,undefined
        -fno-sanitize-recover=all)
target_link_options(input-queue-test PRIVATE -fsanitize=address,undefined)
enable_testing()
add_test(NAME input-queue COMMAND input-queue-test)
