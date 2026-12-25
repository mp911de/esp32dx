---
type: Groma Flow
title: Transmit a guest frame
groma:
  id: transmit-a-guest-frame
---

The Guest network uses the wired Ethernet port. The Radio module serves a separate network.

## Steps

| From | To | Action |
| --- | --- | --- |
| [Guest session](../systems/esp386dx/containers/p4-firmware/components/p4-guest.md "p4-guest") | [NE2000 adapter](../systems/esp386dx/containers/p4-firmware/components/guest-nic.md "guest-nic") | Attach the Guest network callbacks when preparing the machine. |
| [NE2000 adapter](../systems/esp386dx/containers/p4-firmware/components/guest-nic.md "guest-nic") | [Guest network](../systems/esp386dx/containers/p4-firmware/components/net-bridge.md "net-bridge") | Forward a transmitted NE2000 frame through the Guest port. |
| [Guest network](../systems/esp386dx/containers/p4-firmware/components/net-bridge.md "net-bridge") | [Wired LAN](../externals/wired-lan.md "wired-lan") | Submit the frame to the Ethernet driver. |
