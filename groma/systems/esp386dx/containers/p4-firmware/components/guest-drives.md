---
type: C4 Component
title: Drive adapters
status: stable
groma:
  id: guest-drives
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/machine/drives.c
    - scanner: c
      file: firmware/components/machine/optical-drive.c
description: Connects emulated disks and IDE packet requests to media backends.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/machine/optical-drive.c](../../../../../../firmware/components/machine/optical-drive.c) | [firmware/components/optical/optical.c](../../../../../../firmware/components/optical/optical.c) | Forwards packet commands | ATAPI |
| [firmware/components/machine/drives.c](../../../../../../firmware/components/machine/drives.c) | [firmware/components/media/exchange-disc.c](../../../../../../firmware/components/media/exchange-disc.c) | Opens directory as disc | ISO sectors |
