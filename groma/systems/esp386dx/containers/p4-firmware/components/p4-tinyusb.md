---
type: C4 Component
title: USB host stack
status: stable
groma:
  id: p4-tinyusb
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/tinyusb/include/tusb_config.h
description: Configures the pinned TinyUSB host, HID and mass storage classes.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/tinyusb/include/tusb_config.h](../../../../../../firmware/components/tinyusb/include/tusb_config.h) | [TinyUSB](../../../../../externals/tinyusb.md "tinyusb") | Configures host classes | C header |
