---
type: C4 Component
title: Bluetooth input
status: stable
groma:
  id: net-bluetooth
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/network/include/bluetooth.h
    - scanner: c
      file: firmware/components/network/include/pairing.h
    - scanner: c
      file: firmware/components/network/bluetooth/pairing.c
    - scanner: c
      file: firmware/components/network/bluetooth/bluetooth-link.h
    - scanner: c
      file: firmware/components/network/bluetooth/bluetooth-absent.c
    - scanner: c
      file: firmware/components/network/bluetooth/bluetooth.c
    - scanner: c
      file: firmware/components/network/bluetooth/bluetooth-link.c
description: Pairs wireless HID devices and forwards reports to the input sink.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/network/bluetooth/bluetooth-link.c](../../../../../../firmware/components/network/bluetooth/bluetooth-link.c) | [firmware/components/network/radio.c](../../../../../../firmware/components/network/radio.c) | Connects radio | radio_start |
