set(display "${CMAKE_CURRENT_LIST_DIR}/../../firmware/components/display")
set(i2c "${CMAKE_CURRENT_LIST_DIR}/../../firmware/components/i2c")
set(framebuffer "${CMAKE_CURRENT_LIST_DIR}/../../firmware/components/framebuffer")
idf_component_register(SRCS panel-lab.c run.c rig.c link.c verdict.c steps.c packet.c specs.c
        request.c guard.c label.c
        "${display}/board-panel.c" "${display}/panel-modes.c" "${i2c}/board-i2c.c"
        INCLUDE_DIRS . PRIV_INCLUDE_DIRS "${display}" "${i2c}" "${framebuffer}"
        PRIV_REQUIRES esp_lcd esp_hal_lcd esp_driver_i2c esp_driver_usb_serial_jtag esp_hw_support esp_mm esp_timer vfs)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -Wshadow
        -Wnull-dereference -Werror=unused-variable -Werror=unused-function)
target_link_options(${COMPONENT_LIB} INTERFACE
        "-Wl,--wrap=esp_lcd_new_panel_io_dbi" "-Wl,--wrap=esp_lcd_panel_io_tx_param")
