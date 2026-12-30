ASSERT(app_main == _text_start && tuh_mount_cb == _text_start + 8 &&
       tuh_umount_cb == _text_start + 16 && tuh_hid_mount_cb == _text_start + 24 &&
       tuh_hid_set_protocol_complete_cb == _text_start + 32 &&
       tuh_hid_umount_cb == _text_start + 40 && tuh_hid_report_received_cb == _text_start + 48 &&
       tuh_hid_set_report_complete_cb == _text_start + 56 &&
       tuh_hid_get_report_complete_cb == _text_start + 64 &&
       tuh_enum_descriptor_configuration_cb == _text_start + 72,
       "flash: fixed entry points moved")
