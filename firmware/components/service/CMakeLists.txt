set(sources src/server.c src/guest-status.c src/assets.c src/input.c src/console.c src/screen.c src/jpeg-capacity.c src/sound.c src/files.c src/image-files.c src/wifi.c src/bluetooth.c src/radio.c src/guest-control.c src/archive-jobs.c src/socket.c src/system-panel.c src/transfer.c)
if(IDF_TARGET STREQUAL "linux")
    idf_component_register(SRCS ${sources} port/mac/jpeg.c INCLUDE_DIRS include PRIV_INCLUDE_DIRS src
            REQUIRES runtime PRIV_REQUIRES esp_http_server input storage media log network)
    target_link_libraries(${COMPONENT_LIB} PRIVATE "-framework CoreFoundation" "-framework CoreGraphics"
            "-framework ImageIO")
else()
    idf_component_register(SRCS ${sources} port/esp32p4/jpeg.c INCLUDE_DIRS include PRIV_INCLUDE_DIRS src
            REQUIRES runtime PRIV_REQUIRES esp_http_server input storage media esp_driver_jpeg esp_mm log network)
endif()

target_compile_options(${COMPONENT_LIB} PRIVATE -Os)
set_property(SOURCE src/files.c src/image-files.c src/archive-jobs.c src/guest-control.c src/transfer.c APPEND PROPERTY COMPILE_OPTIONS
        -include "${CMAKE_CURRENT_LIST_DIR}/../storage/storage-io.h")
