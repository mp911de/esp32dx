---
type: C4 Component
title: Radio module link
status: stable
groma:
  id: net-hosted
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/network/radio.c
      symbol: radio_start
    - scanner: c
      file: firmware/components/network/radio.h
      symbol: radio_start
description: Starts ESP-Hosted and connects to the Radio module.
---

firmware/sdkconfig.radio and radio/sdkconfig.defaults select the two SDIO ends. The call connects to the ESP-Hosted stack that is linked into the Radio module firmware. radio/main/radio.c starts NVS and the event loop.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/network/radio.c](../../../../../../firmware/components/network/radio.c) | [ESP-Hosted](../../../../../externals/esp-hosted.md "esp-hosted") | Starts the link | SDIO |
| [firmware/components/network/radio.c](../../../../../../firmware/components/network/radio.c) | [radio/main/radio.c](../../../../../../radio/main/radio.c) | Connects to Radio module | ESP-Hosted SDIO |
