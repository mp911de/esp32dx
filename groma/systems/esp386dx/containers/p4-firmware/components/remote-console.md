---
type: C4 Component
title: Remote desktop
status: stable
groma:
  id: remote-console
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/service/include/guest-status.h
      symbol: service_guest_status
    - scanner: c
      file: firmware/components/service/src/jpeg-capacity.h
    - scanner: c
      file: firmware/components/service/src/jpeg-capacity.c
    - scanner: c
      file: firmware/components/service/src/guest-control.c
    - scanner: c
      file: firmware/components/service/src/socket.c
    - scanner: c
      file: firmware/components/service/src/sound.c
    - scanner: c
      file: firmware/components/service/src/screen.c
    - scanner: c
      file: firmware/components/service/port/esp32p4/jpeg.c
    - scanner: c
      file: firmware/components/service/src/input.c
    - scanner: c
      file: firmware/components/service/src/guest-status.c
    - scanner: c
      file: firmware/components/service/port/mac/jpeg.c
description: Streams sound and screen images and receives remote input.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/service/src/input.c](../../../../../../firmware/components/service/src/input.c) | [firmware/components/guest/guest-service.c](../../../../../../firmware/components/guest/guest-service.c) | Delivers Guest input | ServiceSystem |
