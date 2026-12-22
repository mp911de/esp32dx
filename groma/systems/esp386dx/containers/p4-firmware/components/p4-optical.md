---
type: C4 Component
title: USB optical drive
status: stable
groma:
  id: p4-optical
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/optical/cdda.c
    - scanner: c
      file: firmware/components/optical/optical.h
    - scanner: c
      file: firmware/components/optical/optical-usb.h
    - scanner: c
      file: firmware/components/optical/optical.c
    - scanner: c
      file: firmware/components/optical/optical-usb.c
    - scanner: c
      file: firmware/components/optical/cdda.h
description: Issues SCSI commands and reads digital CD audio.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/optical/optical-usb.c](../../../../../../firmware/components/optical/optical-usb.c) | [firmware/components/tinyusb/include/tusb_config.h](../../../../../../firmware/components/tinyusb/include/tusb_config.h) | Exchanges SCSI commands | USB MSC |
