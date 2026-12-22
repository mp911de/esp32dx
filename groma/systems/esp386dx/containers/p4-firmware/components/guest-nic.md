---
type: C4 Component
title: NE2000 adapter
status: stable
groma:
  id: guest-nic
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/machine/ne2000-port.c
description: Connects emulated network frames to host callbacks.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/machine/ne2000-port.c](../../../../../../firmware/components/machine/ne2000-port.c) | [firmware/components/network/bridge/guest-port.c](../../../../../../firmware/components/network/bridge/guest-port.c) | Forwards frames | guest_port_transmit |
