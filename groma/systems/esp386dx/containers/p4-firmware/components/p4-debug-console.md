---
type: C4 Component
title: Debug console
status: stable
groma:
  id: p4-debug-console
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/debug_console/settings.h
    - scanner: c
      file: firmware/components/debug_console/settings-nvs.c
    - scanner: c
      file: firmware/components/debug_console/usb-device.c
    - scanner: c
      file: firmware/components/debug_console/debug-console.c
    - scanner: c
      file: firmware/components/debug_console/settings-file.c
    - scanner: c
      file: firmware/components/debug_console/debug-console.h
description: Exposes USB commands and persists settings across boots.
---
