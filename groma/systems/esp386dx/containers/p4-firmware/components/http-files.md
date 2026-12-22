---
type: C4 Component
title: Media transfers
status: stable
groma:
  id: http-files
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/service/src/transfer.c
    - scanner: c
      file: firmware/components/service/src/archive-jobs.c
    - scanner: c
      file: firmware/components/service/src/image-files.c
    - scanner: c
      file: firmware/components/service/src/files.c
description: Handles file uploads, image operations and archive requests.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/service/src/transfer.c](../../../../../../firmware/components/service/src/transfer.c) | [firmware/components/storage/storage-idf.c](../../../../../../firmware/components/storage/storage-idf.c) | Reserves storage | SDMMC |
| [firmware/components/service/src/image-files.c](../../../../../../firmware/components/service/src/image-files.c) | [firmware/components/media/fat-volume.c](../../../../../../firmware/components/media/fat-volume.c) | Accesses disk contents | FAT |
