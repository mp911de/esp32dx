---
type: Groma Flow
title: Connect Bluetooth input
groma:
  id: connect-bluetooth-input
---

The radio build uses ESP-Hosted over SDIO. This sequence describes the start, not proof of a successful link.

## Steps

| From | To | Action |
| --- | --- | --- |
| [Operator](../actors/operator.md "operator") | [Device startup](../systems/esp386dx/containers/p4-firmware/components/p4-start.md "p4-start") | Start firmware built with radio support. |
| [Device startup](../systems/esp386dx/containers/p4-firmware/components/p4-start.md "p4-start") | [Bluetooth input](../systems/esp386dx/containers/p4-firmware/components/net-bluetooth.md "net-bluetooth") | Register the common input sink. |
| [Bluetooth input](../systems/esp386dx/containers/p4-firmware/components/net-bluetooth.md "net-bluetooth") | [Radio module link](../systems/esp386dx/containers/p4-firmware/components/net-hosted.md "net-hosted") | Start ESP-Hosted from the Bluetooth link. |
| [Radio module link](../systems/esp386dx/containers/p4-firmware/components/net-hosted.md "net-hosted") | [Radio startup](../systems/esp386dx/containers/radio-firmware/components/radio-start.md "radio-start") | Connect to the Radio module that runs the hosted stack. |
