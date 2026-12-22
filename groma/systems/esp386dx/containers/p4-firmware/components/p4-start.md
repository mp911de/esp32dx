---
type: C4 Component
title: Device startup
status: stable
groma:
  id: p4-start
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/main/failure.c
    - scanner: c
      file: firmware/main/roms.c
    - scanner: c
      file: firmware/main/device-status.c
    - scanner: c
      file: firmware/main/failure.h
    - scanner: c
      file: firmware/main/roms.h
      symbol: roms_start
    - scanner: c
      file: firmware/main/app-splash.c
    - scanner: c
      file: firmware/main/memory-budget.c
    - scanner: c
      file: firmware/main/disk-problem.c
      symbol: disk_problem
    - scanner: c
      file: firmware/main/disk-problem.h
      symbol: disk_problem
    - scanner: c
      file: firmware/main/memory-budget.h
      symbol: memory_budget_apply
    - scanner: c
      file: firmware/main/device-status.h
    - scanner: c
      file: firmware/main/main.c
    - scanner: c
      file: firmware/main/app-framebuffer.c
      symbol: app_framebuffer_create
    - scanner: c
      file: firmware/main/app-splash.h
    - scanner: c
      file: firmware/main/app-framebuffer.h
      symbol: app_framebuffer_create
    - scanner: c
      file: firmware/main/mac.c
description: Reserves memory, starts peripherals and selects guest or recovery mode.
---

main.c is the entry of the Device firmware. mac.c is the entry of the former Mac build. Its other sources under firmware/native are gone, so it no longer builds.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/main/mac.c](../../../../../../firmware/main/mac.c) | [firmware/components/guest/guest-service.c](../../../../../../firmware/components/guest/guest-service.c) | Starts host session | GuestConfig |
| [firmware/main/main.c](../../../../../../firmware/main/main.c) | [firmware/components/guest/guest-service.c](../../../../../../firmware/components/guest/guest-service.c) | Starts guest | GuestConfig |
| [firmware/main/main.c](../../../../../../firmware/main/main.c) | [firmware/components/recovery/recovery.c](../../../../../../firmware/components/recovery/recovery.c) | Selects recovery | ServiceSystem |
| [firmware/main/main.c](../../../../../../firmware/main/main.c) | [firmware/components/storage/storage-idf.c](../../../../../../firmware/components/storage/storage-idf.c) | Mounts card | SDMMC |
| [firmware/main/main.c](../../../../../../firmware/main/main.c) | [firmware/components/display/port-p4.c](../../../../../../firmware/components/display/port-p4.c) | Starts display | Framebuffer |
| [firmware/main/main.c](../../../../../../firmware/main/main.c) | [firmware/components/sound/port-p4.c](../../../../../../firmware/components/sound/port-p4.c) | Starts playback | I2S |
| [firmware/main/main.c](../../../../../../firmware/main/main.c) | [firmware/components/service/src/server.c](../../../../../../firmware/components/service/src/server.c) | Binds service | ServiceSystem |
| [firmware/main/main.c](../../../../../../firmware/main/main.c) | [firmware/components/input/usb.c](../../../../../../firmware/components/input/usb.c) | Registers input sink | InputSink |
| [firmware/main/main.c](../../../../../../firmware/main/main.c) | [firmware/components/network/bluetooth/bluetooth.c](../../../../../../firmware/components/network/bluetooth/bluetooth.c) | Starts wireless input | InputSink |
| [firmware/main/main.c](../../../../../../firmware/main/main.c) | [firmware/components/touch/port-touch.c](../../../../../../firmware/components/touch/port-touch.c) | Registers touch sink | InputSink |
| [firmware/main/main.c](../../../../../../firmware/main/main.c) | [firmware/components/openrazer/openrazer.c](../../../../../../firmware/components/openrazer/openrazer.c) | Starts lighting | USB |
| [firmware/main/main.c](../../../../../../firmware/main/main.c) | [firmware/components/trace/trace.c](../../../../../../firmware/components/trace/trace.c) | Starts optional trace | UART |
| [firmware/main/main.c](../../../../../../firmware/main/main.c) | [firmware/components/runtime/psram.c](../../../../../../firmware/components/runtime/psram.c) | Checks available memory | PSRAM |
| [firmware/main/roms.c](../../../../../../firmware/main/roms.c) | [Boot ROMs](boot-roms.md "boot-roms") | Loads BIOS images | SeaBIOS |
| [firmware/main/main.c](../../../../../../firmware/main/main.c) | [firmware/components/debug_console/usb-device.c](../../../../../../firmware/components/debug_console/usb-device.c) | Starts console | USB |
