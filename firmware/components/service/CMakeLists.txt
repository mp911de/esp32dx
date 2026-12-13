set(sources src/server.c src/assets.c src/input.c src/console.c src/screen.c src/jpeg-capacity.c src/sound.c src/files.c src/image.c src/wifi.c src/bluetooth.c src/radio.c src/control.c src/jobs.c)
set(web web/index.html web/app.css web/app.js)
if(IDF_TARGET STREQUAL "linux")
    idf_component_register(SRCS ${sources} port/mac/jpeg.c port/mac/wifi.c INCLUDE_DIRS include PRIV_INCLUDE_DIRS src
            REQUIRES esp_http_server PRIV_REQUIRES storage archive diskview log priority psram radio EMBED_FILES ${web})
    target_link_libraries(${COMPONENT_LIB} PRIVATE "-framework CoreFoundation" "-framework CoreGraphics"
            "-framework ImageIO")
else()
    idf_build_get_property(radio ESP386_RADIO)
    set(wifi port/esp32p4/wifi.c)
    set(radio_requires "")
    if(radio)
        set(wifi port/esp32p4/wifi-radio.c)
        set(radio_requires esp_wifi esp_netif esp_event esp_hosted lwip)
    endif()
    idf_component_register(SRCS ${sources} port/esp32p4/jpeg.c ${wifi} INCLUDE_DIRS include PRIV_INCLUDE_DIRS src
            REQUIRES esp_http_server PRIV_REQUIRES storage archive diskview esp_driver_jpeg esp_mm log priority psram radio ${radio_requires}
            EMBED_FILES ${web})
endif()

set_property(SOURCE src/files.c src/image.c src/jobs.c src/control.c APPEND PROPERTY COMPILE_OPTIONS
        -include "${CMAKE_CURRENT_LIST_DIR}/../storage/storage-io.h")
