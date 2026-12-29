idf_component_register(SRCS "guest.c" "boot.c" "guest-media.c" "guest-service.c" "guest-input.c" "text-stream.c" "boot-media.c" "floppy.c" INCLUDE_DIRS "include"
        REQUIRES network framebuffer runtime service
        PRIV_REQUIRES debug_console esp_hw_support esp_system freertos heap input log machine media preboot sound storage)
