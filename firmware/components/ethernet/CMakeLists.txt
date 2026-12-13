if(IDF_TARGET STREQUAL "linux")
    idf_component_register(SRCS ethernet.c INCLUDE_DIRS "." REQUIRES guestnet)
else()
    idf_component_register(SRCS ethernet.c ethernet-idf.c INCLUDE_DIRS "."
            REQUIRES guestnet PRIV_REQUIRES esp_eth esp_event esp_hw_support esp_netif esp_timer freertos priority)
endif()
