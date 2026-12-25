---
type: Groma Flow
title: Boot a guest
groma:
  id: boot-a-guest
---

The normal Device path starts in firmware/main/main.c. Safe mode or a startup failure selects recovery instead.

## Steps

| From | To | Action |
| --- | --- | --- |
| [Operator](../actors/operator.md "operator") | [Device startup](../systems/esp386dx/containers/p4-firmware/components/p4-start.md "p4-start") | Power on the board and read the saved settings. |
| [Device startup](../systems/esp386dx/containers/p4-firmware/components/p4-start.md "p4-start") | [SD storage](../systems/esp386dx/containers/p4-firmware/components/p4-storage.md "p4-storage") | Mount the SD card before selecting media. |
| [Device startup](../systems/esp386dx/containers/p4-firmware/components/p4-start.md "p4-start") | [Boot ROMs](../systems/esp386dx/containers/p4-firmware/components/boot-roms.md "boot-roms") | Load the BIOS and VGA ROMs. |
| [Device startup](../systems/esp386dx/containers/p4-firmware/components/p4-start.md "p4-start") | [Guest session](../systems/esp386dx/containers/p4-firmware/components/p4-guest.md "p4-guest") | Start the Guest task with the display, media and audio callbacks. |
| [Guest session](../systems/esp386dx/containers/p4-firmware/components/p4-guest.md "p4-guest") | [Boot selection](../systems/esp386dx/containers/p4-firmware/components/guest-boot.md "guest-boot") | Show the boot screen and poll for a decision. |
| [Boot selection](../systems/esp386dx/containers/p4-firmware/components/guest-boot.md "guest-boot") | [Pre-boot screen](../systems/esp386dx/containers/p4-firmware/components/p4-preboot.md "p4-preboot") | Read the disk, speed and FPU choices. |
| [Boot selection](../systems/esp386dx/containers/p4-firmware/components/guest-boot.md "guest-boot") | [Machine lifecycle](../systems/esp386dx/containers/p4-firmware/components/machine-core.md "machine-core") | Apply the choices and call machine_boot. |
| [Machine lifecycle](../systems/esp386dx/containers/p4-firmware/components/machine-core.md "machine-core") | [Guest clock](../systems/esp386dx/containers/p4-firmware/components/guest-clock.md "guest-clock") | Reset the CPU clock for this boot. |
| [Machine lifecycle](../systems/esp386dx/containers/p4-firmware/components/machine-core.md "machine-core") | [PC chipset](../systems/esp386dx/containers/p4-firmware/components/pc-chipset.md "pc-chipset") | Start the PC with pc_boot. |
