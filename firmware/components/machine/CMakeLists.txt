if(IDF_TARGET STREQUAL "linux")
    idf_component_register(SRCS machine.c guest-timer.c allocation.c platform.c platform-host.c screen.c INCLUDE_DIRS "." REQUIRES tiny386 guestnet picture PRIV_REQUIRES exchange freertos storage)
    return()
endif()
idf_component_register(SRCS machine.c guest-timer.c allocation.c platform.c platform-esp.c screen.c INCLUDE_DIRS "."
        REQUIRES tiny386 guestnet picture PRIV_REQUIRES exchange esp_timer freertos psram storage)
foreach(entry machine_new machine_step machine_reset machine_sound machine_key machine_leds machine_mouse machine_floppy machine_cdrom machine_network_port)
    target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--undefined=${entry}")
endforeach()
