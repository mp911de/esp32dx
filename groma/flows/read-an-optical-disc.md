---
type: Groma Flow
title: Read an optical disc
groma:
  id: read-an-optical-disc
---

The physical drive path forwards emulated IDE packet requests to USB mass storage.

## Steps

| From | To | Action |
| --- | --- | --- |
| [Drive adapters](../systems/esp386dx/containers/p4-firmware/components/guest-drives.md "guest-drives") | [USB optical drive](../systems/esp386dx/containers/p4-firmware/components/p4-optical.md "p4-optical") | Translate a Guest read into a request for the current disc generation. |
| [USB optical drive](../systems/esp386dx/containers/p4-firmware/components/p4-optical.md "p4-optical") | [USB host stack](../systems/esp386dx/containers/p4-firmware/components/p4-tinyusb.md "p4-tinyusb") | Issue the SCSI transfer over USB. |
