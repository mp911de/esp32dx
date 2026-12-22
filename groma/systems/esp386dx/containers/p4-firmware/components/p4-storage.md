---
type: C4 Component
title: SD storage
status: stable
groma:
  id: p4-storage
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/storage/staging.c
    - scanner: c
      file: firmware/components/storage/storage-idf.c
    - scanner: c
      file: firmware/components/storage/storage.h
    - scanner: c
      file: firmware/components/storage/storage.c
    - scanner: c
      file: firmware/components/storage/archive.c
    - scanner: c
      file: firmware/components/storage/storage-io.h
    - scanner: c
      file: firmware/components/storage/staging.h
    - scanner: c
      file: firmware/components/storage/sd-controller.c
    - scanner: c
      file: firmware/components/storage/archive.h
description: Manages SD access, staged writes and archives.
---

The SDMMC backend mounts FAT at /sdcard. The storage component also links miniz for archives. The mounted filesystem carries disk images and optional BART modules.
