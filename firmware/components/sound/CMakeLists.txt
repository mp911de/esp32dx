set(sources "sound.c")
if(CONFIG_ESP386_AUDIO_RECORDING)
    list(APPEND sources "capture.c" "capture-files.c")
    set_property(SOURCE capture-files.c APPEND PROPERTY COMPILE_OPTIONS
            -include "${CMAKE_CURRENT_LIST_DIR}/../storage/storage-io.h")
endif()
if(NOT IDF_TARGET STREQUAL "linux")
    list(APPEND sources "port-p4.c")
    set(feedback "feedback/brightness.pcm" "feedback/volume.pcm")
    set(platform_requires i2c esp_codec_dev esp_driver_i2s esp_driver_gpio)
endif()
idf_component_register(SRCS ${sources} INCLUDE_DIRS "."
        PRIV_REQUIRES freertos machine runtime service storage ${platform_requires}
        EMBED_FILES ${feedback})
