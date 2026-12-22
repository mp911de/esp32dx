---
type: C4 Component
title: Service Wi-Fi
status: stable
groma:
  id: net-wifi
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/network/network-time.c
    - scanner: c
      file: firmware/components/network/wifi/wifi.c
    - scanner: c
      file: firmware/components/network/wifi/wifi-absent.c
    - scanner: c
      file: firmware/components/network/include/wifi.h
    - scanner: c
      file: firmware/components/network/include/network-time.h
description: Configures wireless service connectivity and network time.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/network/wifi/wifi.c](../../../../../../firmware/components/network/wifi/wifi.c) | [firmware/components/network/radio.c](../../../../../../firmware/components/network/radio.c) | Connects radio | radio_start |
