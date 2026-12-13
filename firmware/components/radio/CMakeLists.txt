if(IDF_TARGET STREQUAL "linux")
    idf_component_register(SRCS pairing.c radio.c link-simulated.c INCLUDE_DIRS include
            REQUIRES esp_common input PRIV_REQUIRES freertos priority)
    return()
endif()
idf_build_get_property(radio ESP386_RADIO)
if(radio)
    idf_component_register(SRCS pairing.c radio.c link-bluedroid.c INCLUDE_DIRS include
            REQUIRES esp_common input PRIV_REQUIRES bt esp_event esp_hid esp_hosted esp_hw_support freertos log nvs_flash priority)
else()
    idf_component_register(SRCS pairing.c absent.c INCLUDE_DIRS include REQUIRES esp_common input)
endif()
