---
type: C4 Component
title: Service interface
status: stable
groma:
  id: http-service
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/service/src/assets.c
    - scanner: c
      file: firmware/components/service/src/internal.h
    - scanner: c
      file: firmware/components/service/src/bluetooth.c
    - scanner: c
      file: firmware/components/service/src/server.c
    - scanner: c
      file: firmware/components/service/src/console.c
    - scanner: c
      file: firmware/components/service/src/radio.c
    - scanner: c
      file: firmware/components/service/include/service.h
    - scanner: c
      file: firmware/components/service/src/wifi.c
    - scanner: c
      file: firmware/components/service/src/system-panel.c
description: Registers routes, serves assets and manages Device settings.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/service/src/wifi.c](../../../../../../firmware/components/service/src/wifi.c) | [firmware/components/network/wifi/wifi.c](../../../../../../firmware/components/network/wifi/wifi.c) | Manages network | Wi-Fi |
| [firmware/components/service/src/bluetooth.c](../../../../../../firmware/components/service/src/bluetooth.c) | [firmware/components/network/bluetooth/pairing.c](../../../../../../firmware/components/network/bluetooth/pairing.c) | Manages pairing | Bluetooth |
| [firmware/components/service/src/server.c](../../../../../../firmware/components/service/src/server.c) | [firmware/components/service/src/input.c](../../../../../../firmware/components/service/src/input.c) | Registers remote input | HTTP |
| [firmware/components/service/src/server.c](../../../../../../firmware/components/service/src/server.c) | [firmware/components/service/src/files.c](../../../../../../firmware/components/service/src/files.c) | Routes file requests | HTTP |
