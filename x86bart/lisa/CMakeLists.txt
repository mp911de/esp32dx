cmake_minimum_required(VERSION 3.24)
project(lisa C)

add_library(lisa STATIC ir.c tier.c)
target_include_directories(lisa PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(lisa PUBLIC c_std_11)
target_compile_options(lisa PRIVATE -Wall -Wextra -Werror)

add_executable(lisa-cli main.c)
target_link_libraries(lisa-cli PRIVATE lisa)
target_compile_options(lisa-cli PRIVATE -Wall -Wextra -Werror)
set_target_properties(lisa-cli PROPERTIES OUTPUT_NAME lisa)
