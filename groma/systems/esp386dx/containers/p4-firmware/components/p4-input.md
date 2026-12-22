---
type: C4 Component
title: USB and input routing
status: stable
groma:
  id: p4-input
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/input/mouse.c
    - scanner: c
      file: firmware/components/input/media.c
    - scanner: c
      file: firmware/components/input/key-state.c
    - scanner: c
      file: firmware/components/input/include/levels.h
      symbol: levels_press
    - scanner: c
      file: firmware/components/input/levels.c
    - scanner: c
      file: firmware/components/input/keyboard.c
    - scanner: c
      file: firmware/components/input/descriptor.h
    - scanner: c
      file: firmware/components/input/include/touch-gestures.h
    - scanner: c
      file: firmware/components/input/usb-devices.c
    - scanner: c
      file: firmware/components/input/usb.c
    - scanner: c
      file: firmware/components/input/touch-gestures.c
    - scanner: c
      file: firmware/components/input/descriptor.c
    - scanner: c
      file: firmware/components/input/include/input_usb.h
    - scanner: c
      file: firmware/components/input/include/usb-devices.h
    - scanner: c
      file: firmware/components/input/include/input.h
description: Decodes HID reports and merges input state across sources.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/input/usb.c](../../../../../../firmware/components/input/usb.c) | [firmware/components/tinyusb/include/tusb_config.h](../../../../../../firmware/components/tinyusb/include/tusb_config.h) | Receives HID reports | USB HID |
