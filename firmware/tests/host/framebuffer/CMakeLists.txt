cmake_minimum_required(VERSION 3.22)
project(framebuffer C)

get_filename_component(FRAMEBUFFER "${CMAKE_CURRENT_LIST_DIR}/../../../components/framebuffer" ABSOLUTE)
add_executable(framebuffer-test framebuffer-test.c "${FRAMEBUFFER}/framebuffer.c")
target_include_directories(framebuffer-test PRIVATE "${FRAMEBUFFER}")
target_compile_options(framebuffer-test PRIVATE -std=gnu17 -g -Wall -Wextra -Werror -fsanitize=address,undefined
        -fno-sanitize-recover=all)
target_link_options(framebuffer-test PRIVATE -fsanitize=address,undefined)
enable_testing()
add_test(NAME framebuffer COMMAND framebuffer-test)
