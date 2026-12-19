.section .esp386.entries,"ax",@progbits
.option norelax
.option norvc

.macro fixed_entry name
.global \name
.type \name, @function
\name:
    tail esp386_\name
.size \name, .-\name
.endm

// Fixed entry for app_main keeps caller sectors stable during differential flashing.
fixed_entry app_main

// Fixed entry for tuh_mount_cb keeps caller sectors stable during differential flashing.
fixed_entry tuh_mount_cb

// Fixed entry for tuh_umount_cb keeps caller sectors stable during differential flashing.
fixed_entry tuh_umount_cb

// Fixed entry for tuh_hid_mount_cb keeps caller sectors stable during differential flashing.
fixed_entry tuh_hid_mount_cb

// Fixed entry for tuh_hid_set_protocol_complete_cb keeps caller sectors stable during differential flashing.
fixed_entry tuh_hid_set_protocol_complete_cb

// Fixed entry for tuh_hid_umount_cb keeps caller sectors stable during differential flashing.
fixed_entry tuh_hid_umount_cb

// Fixed entry for tuh_hid_report_received_cb keeps caller sectors stable during differential flashing.
fixed_entry tuh_hid_report_received_cb

// Fixed entry for tuh_hid_set_report_complete_cb keeps caller sectors stable during differential flashing.
fixed_entry tuh_hid_set_report_complete_cb

// Fixed entry for tuh_hid_get_report_complete_cb keeps caller sectors stable during differential flashing.
fixed_entry tuh_hid_get_report_complete_cb

// Fixed entry for tuh_enum_descriptor_configuration_cb keeps caller sectors stable during differential flashing.
fixed_entry tuh_enum_descriptor_configuration_cb
