---
type: C4 Component
title: Guest network
status: stable
groma:
  id: net-bridge
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/network/bridge/ethernet.c
    - scanner: c
      file: firmware/components/network/bridge/bridge.c
    - scanner: c
      file: firmware/components/network/include/guest-port.h
    - scanner: c
      file: firmware/components/network/bridge/offline.h
      symbol: offline_answer
    - scanner: c
      file: firmware/components/network/include/ethernet.h
    - scanner: c
      file: firmware/components/network/bridge/guest-port.c
    - scanner: c
      file: firmware/components/network/bridge/offline.c
    - scanner: c
      file: firmware/components/network/include/bridge.h
description: Moves guest frames between the PC and wired Ethernet.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/network/bridge/ethernet.c](../../../../../../firmware/components/network/bridge/ethernet.c) | [Wired LAN](../../../../../externals/wired-lan.md "wired-lan") | Transmits frames | Ethernet |
