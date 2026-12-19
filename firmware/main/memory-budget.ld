budget_internal_free_low = ORIGIN(sram_low) + LENGTH(sram_low) - _heap_start;
budget_internal_free_high = ORIGIN(sram_high) + LENGTH(sram_high) - _heap_start_high;
ASSERT(budget_internal_free_low + budget_internal_free_high >= budget_internal_bytes + budget_internal_margin,
       "internal RAM: the counted internal-only allocations and their margin exceed the free DIRAM")
ASSERT(budget_internal_free_high >= budget_internal_largest,
       "internal RAM: the largest internal-only allocation exceeds the largest free DIRAM span")
budget_firmware_pages = ALIGN(_instruction_reserved_end, 0x10000) - (_instruction_reserved_start & ~0xffff)
                      + ALIGN(_rodata_reserved_end, 0x10000) - (_rodata_reserved_start & ~0xffff);
budget_firmware_used = budget_firmware_pages + _ext_ram_bss_end - _ext_ram_bss_start;
ASSERT(budget_firmware_used <= budget_firmware_bytes,
       "PSRAM: firmware pages and external BSS exceed their budget")
ASSERT(app_main == _text_start && tuh_mount_cb == _text_start + 8 &&
       tuh_umount_cb == _text_start + 16 && tuh_hid_mount_cb == _text_start + 24 &&
       tuh_hid_set_protocol_complete_cb == _text_start + 32 &&
       tuh_hid_umount_cb == _text_start + 40 && tuh_hid_report_received_cb == _text_start + 48 &&
       tuh_hid_set_report_complete_cb == _text_start + 56 &&
       tuh_hid_get_report_complete_cb == _text_start + 64 &&
       tuh_enum_descriptor_configuration_cb == _text_start + 72,
       "flash: fixed entry points moved")
